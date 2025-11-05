#include "ndkcamera.h"

#include <string>

#include <android/log.h>

#include <chrono>

#include <opencv2/core/core.hpp>

#include "mat.h"


static void onDisconnected(void* context, ACameraDevice* device)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onDisconnected %p", device);
}

static void onError(void* context, ACameraDevice* device, int error)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onError %p %d", device, error);
}

static void onImageAvailable(void* context, AImageReader* reader)
{
    //测量CPU处理帧率（两次调用该回调函数的时间）
    static auto last_cpu_time = std::chrono::steady_clock::now();   // 只调用一次，单位是ns
    auto current_cpu_time = std::chrono::steady_clock::now();
    auto diff_ms = std::chrono::duration_cast<std::chrono::milliseconds>(current_cpu_time - last_cpu_time).count();
    last_cpu_time = current_cpu_time;

    if (diff_ms > 0) {
        float cpu_fps = 1000.0f / diff_ms;
        __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "CPU Processing Rate: %.2f FPS (Interval: %lld ms)", cpu_fps, diff_ms);
    }

    AImage* image = 0;
    media_status_t status = AImageReader_acquireLatestImage(reader, &image);

    if (status != AMEDIA_OK)
    {
        return;
    }

    //测量硬件相机帧率
    static int64_t last_timestamp_ns = 0;
    int64_t current_timestamp_ns = 0;
    AImage_getTimestamp(image, &current_timestamp_ns);  //硬件相机曝光时间

    if (last_timestamp_ns > 0)
    {
        int64_t diff_ns = current_timestamp_ns - last_timestamp_ns;
        if (diff_ns > 0)
        {
            float hardware_fps = 1e9f / diff_ns;
            __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "Hardware Frame Rate: %.2f FPS  (Interval : %lld ns)", hardware_fps, (long long)diff_ns);
        }
    }
    last_timestamp_ns = current_timestamp_ns;

    int32_t format;
    AImage_getFormat(image, &format);

    // format == AIMAGE_FORMAT_YUV_420_888

    int32_t width = 0;
    int32_t height = 0;
    AImage_getWidth(image, &width);     // 查询图像的像素宽度
    AImage_getHeight(image, &height);   // 像素高度

    __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "实际分辨率: %d x %d", width, height);

    int32_t y_pixelStride = 0;
    int32_t u_pixelStride = 0;
    int32_t v_pixelStride = 0;
    AImage_getPlanePixelStride(image, 0, &y_pixelStride); // Y平面的像素步长，通常是1
    AImage_getPlanePixelStride(image, 1, &u_pixelStride); // U平面的像素步长，如果是1，说明U和V分量是分块存放，如果是2，说明U和V是交错存放
    AImage_getPlanePixelStride(image, 2, &v_pixelStride);

    int32_t y_rowStride = 0;
    int32_t u_rowStride = 0;
    int32_t v_rowStride = 0;
    AImage_getPlaneRowStride(image, 0, &y_rowStride);   // 一行Y分量在内存中占用的字节数
    AImage_getPlaneRowStride(image, 1, &u_rowStride);   
    AImage_getPlaneRowStride(image, 2, &v_rowStride);

    uint8_t* y_data = 0;
    uint8_t* u_data = 0;
    uint8_t* v_data = 0;
    int y_len = 0;
    int u_len = 0;
    int v_len = 0;
    AImage_getPlaneData(image, 0, &y_data, &y_len);  // Y分量在内存中的起始位置，和占用内存的总字节长度
    AImage_getPlaneData(image, 1, &u_data, &u_len);
    AImage_getPlaneData(image, 2, &v_data, &v_len);

    if (u_data == v_data + 1 && v_data == y_data + width * height && y_pixelStride == 1 && u_pixelStride == 2 && v_pixelStride == 2 && y_rowStride == width && u_rowStride ==  width && v_rowStride == width)  // u_rowstride 和 v_rowstride描述的都是统一的UV平面
    {
        // 已经是 nv21 的格式 ，Y分量单独存放，然后VU分量交错排列
        ((NdkCamera*)context)->on_image((unsigned char*)y_data, (int)width, (int)height); // 因为该回调函数是静态函数，所以在注册监听的时候，
    }                                                                                     // 将this存进了listener.context，进入回调后，将void* context强转为NdkCamera*，再调用实例方法on_image
    else
    {
        // 创建 nv21
        unsigned char* nv21 = new unsigned char[width * height + width * height / 2];
        {
            // Y
            unsigned char* yptr = nv21;
            for (int y=0; y<height; y++)
            {
                const unsigned char* y_data_ptr = y_data + y_rowStride * y;
                for (int x=0; x<width; x++)
                {
                    yptr[0] = y_data_ptr[0];
                    yptr++;
                    y_data_ptr += y_pixelStride;
                }
            }
            // UV
            unsigned char* uvptr = nv21 + width * height;
            for (int y=0; y<height/2; y++)
            {
                const unsigned char* v_data_ptr = v_data + v_rowStride * y;
                const unsigned char* u_data_ptr = u_data + u_rowStride * y;
                for (int x=0; x<width/2; x++)
                {
                    uvptr[0] = v_data_ptr[0];
                    uvptr[1] = u_data_ptr[0];
                    uvptr += 2;
                    v_data_ptr += v_pixelStride;
                    u_data_ptr += u_pixelStride;
                }
            }
        }
        ((NdkCamera*)context)->on_image((unsigned char*)nv21, (int)width, (int)height);
        delete[] nv21; // 避免内存泄漏
    }
    AImage_delete(image); // 归还这帧图像的底层缓冲给AImage_Reader，因为AImage_Reader的缓冲槽只有两帧
}

static void onSessionActive(void* context, ACameraCaptureSession *session)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onSessionActive %p", session);
}

static void onSessionReady(void* context, ACameraCaptureSession *session)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onSessionReady %p", session);
}

static void onSessionClosed(void* context, ACameraCaptureSession *session)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onSessionClosed %p", session);
}

void onCaptureFailed(void* context, ACameraCaptureSession* session, ACaptureRequest* request, ACameraCaptureFailure* failure)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onCaptureFailed %p %p %p", session, request, failure);
}

void onCaptureSequenceCompleted(void* context, ACameraCaptureSession* session, int sequenceId, int64_t frameNumber)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onCaptureSequenceCompleted %p %d %ld", session, sequenceId, frameNumber);
}

void onCaptureSequenceAborted(void* context, ACameraCaptureSession* session, int sequenceId)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onCaptureSequenceAborted %p %d", session, sequenceId);
}

void onCaptureCompleted(void* context, ACameraCaptureSession* session, ACaptureRequest* request, const ACameraMetadata* result)
{
//     __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "onCaptureCompleted %p %p %p", session, request, result);
}

NdkCamera::NdkCamera()
{
    camera_facing = 0;
    camera_orientation = 0;

    camera_manager = 0;
    camera_device = 0;
    image_reader = 0;
    image_reader_surface = 0;
    image_reader_target = 0;
    capture_request = 0;
    capture_session_output_container = 0;
    capture_session_output = 0;
    capture_session = 0;


    // 设置ImageReader和它的Surface
    {   
        // 默认使用1080P分辨率
        AImageReader_new(1920, 1080, AIMAGE_FORMAT_YUV_420_888, 2, &image_reader); //图像缓冲区

        // 设置一个监听器，当有新图像写入image_reader的Surface时，会异步调用onImageAvaiable函数
        AImageReader_ImageListener listener; 
        listener.context = this;  
        listener.onImageAvailable = onImageAvailable; // 将onImageAvailable函数的地址赋值给listener的成员

        AImageReader_setImageListener(image_reader, &listener); // 注册监听器

        // 从图像读取器获取一个"窗口"（Surface），相机将把图像数据渲染到这个窗口上
        AImageReader_getWindow(image_reader, &image_reader_surface);

        // 增加对这个窗口的引用计数，防止它被意外释放
        ANativeWindow_acquire(image_reader_surface);
    }
}

NdkCamera::~NdkCamera()
{
    close();  // 关停相机管线

    if (image_reader)
    {
        AImageReader_delete(image_reader);
        image_reader = 0;
    }

    if (image_reader_surface)
    {
        ANativeWindow_release(image_reader_surface);
        image_reader_surface = 0;
    }
}

int NdkCamera::open(int _camera_facing)
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "open");

    camera_facing = _camera_facing;

    camera_manager = ACameraManager_create();

    // 找到相机设备
    std::string camera_id;
    {
        ACameraIdList* camera_id_list = 0; // ACameraIdList结构体
        ACameraManager_getCameraIdList(camera_manager, &camera_id_list);

        for (int i = 0; i < camera_id_list->numCameras; ++i)
        {
            const char* id = camera_id_list->cameraIds[i];
            ACameraMetadata* camera_metadata = 0;
            ACameraManager_getCameraCharacteristics(camera_manager, id, &camera_metadata);

            // 请求 前后置
            acamera_metadata_enum_android_lens_facing_t facing = ACAMERA_LENS_FACING_FRONT;
            {
                ACameraMetadata_const_entry e = { 0 };
                ACameraMetadata_getConstEntry(camera_metadata, ACAMERA_LENS_FACING, &e);
                facing = (acamera_metadata_enum_android_lens_facing_t)e.data.u8[0];
            }
            if (camera_facing == 0 && facing != ACAMERA_LENS_FACING_FRONT)
            {
                ACameraMetadata_free(camera_metadata);
                continue;
            }
            if (camera_facing == 1 && facing != ACAMERA_LENS_FACING_BACK)
            {
                ACameraMetadata_free(camera_metadata);
                continue;
            }
            camera_id = id; // 将id指针指向的字符串赋值给camera_id

            // 请求 方向
            int orientation = 0;
            {
                ACameraMetadata_const_entry e = { 0 };
                ACameraMetadata_getConstEntry(camera_metadata, ACAMERA_SENSOR_ORIENTATION, &e);

                orientation = (int)e.data.i32[0];
            }
            camera_orientation = orientation; // 前置摄像头一般为90°，后置一般为270°

            // 查询并打印YUV_420_888格式支持的分辨率
            {
                ACameraMetadata_const_entry e = { 0 };
                ACameraMetadata_getConstEntry(camera_metadata, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &e);
                __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "=== YUV_420_888 支持的分辨率列表 ===");
                // 每个配置包含4个值：format, width, height, input/output
                for (int j = 0; j < e.count; j += 4) {
                    int32_t format = e.data.i32[j];
                    int32_t width = e.data.i32[j + 1];
                    int32_t height = e.data.i32[j + 2];
                    int32_t input_output = e.data.i32[j + 3]; // 0 = output, 1 = input
                    // 只打印YUV_420_888格式且为输出流的分辨率
                    if (format == AIMAGE_FORMAT_YUV_420_888 && input_output == 0) 
                    {
                        __android_log_print(ANDROID_LOG_INFO, "NdkCamera",
                            "支持的YUV_420_888分辨率: %d x %d", width, height);
                    }
                }
                __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "=== 分辨率列表结束 ===");
            }
            ACameraMetadata_free(camera_metadata);
            break; // 检测到正确的相机设备和得到orientation后就跳出for循环，不再检测后续的相机设备
        }
        ACameraManager_deleteCameraIdList(camera_id_list); // 释放指针
    }

    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "open %s %d", camera_id.c_str(), camera_orientation);

    // 设置相机状态回调函数并打开相机
    {
        ACameraDevice_StateCallbacks camera_device_state_callbacks; 
        camera_device_state_callbacks.context = this;
        camera_device_state_callbacks.onDisconnected = onDisconnected;
        camera_device_state_callbacks.onError = onError;
        // 有一个内部线程，异步函数，如果打开相机成功，camera_device是输出参数，如果相机打开成功指向有效的相机设备，如果不成功将保持为空
        ACameraManager_openCamera(camera_manager, camera_id.c_str(), &camera_device_state_callbacks, &camera_device);
    }

    // 捕获请求，Reader的目标格式也成为捕获请求的一部分
    {
        ACameraDevice_createCaptureRequest(camera_device, TEMPLATE_PREVIEW , &capture_request); // TEMPLATE_PREVIEW；TEMPLATE_RECORD；TEMPLATE_VIDEO_SNAPSHOT
        // 将imaga_reader_surface封装成一个ACameraOutputTarget对象，因为ACaptureRequest_addTarget需要ACameraOutputTarget类
        ACameraOutputTarget_create(image_reader_surface, &image_reader_target);
        ACaptureRequest_addTarget(capture_request, image_reader_target);
    }

    // 启用捕获会话
    {
        ACameraCaptureSession_stateCallbacks camera_capture_session_state_callbacks;
        camera_capture_session_state_callbacks.context = this;
        camera_capture_session_state_callbacks.onActive = onSessionActive; // 正式处理捕获请求
        camera_capture_session_state_callbacks.onReady = onSessionReady;   // 会话配置完成，准备好接收请求
        camera_capture_session_state_callbacks.onClosed = onSessionClosed; // 会话关闭
        
        // 把image_reader_surface设置为会话输出界面，并放到容器中
        ACaptureSessionOutputContainer_create(&capture_session_output_container);
        ACaptureSessionOutput_create(image_reader_surface, &capture_session_output);
        ACaptureSessionOutputContainer_add(capture_session_output_container, capture_session_output);
        
        // 使用指定的相机设备、输出目标和状态回调，创建一个捕获会话
        ACameraDevice_createCaptureSession(camera_device, capture_session_output_container, &camera_capture_session_state_callbacks, &capture_session);
        ACameraCaptureSession_captureCallbacks camera_capture_session_capture_callbacks;
        camera_capture_session_capture_callbacks.context = this;
        camera_capture_session_capture_callbacks.onCaptureStarted = 0;
        camera_capture_session_capture_callbacks.onCaptureProgressed = 0;
        camera_capture_session_capture_callbacks.onCaptureCompleted = onCaptureCompleted;
        camera_capture_session_capture_callbacks.onCaptureFailed = onCaptureFailed;
        camera_capture_session_capture_callbacks.onCaptureSequenceCompleted = onCaptureSequenceCompleted;
        camera_capture_session_capture_callbacks.onCaptureSequenceAborted = onCaptureSequenceAborted;
        camera_capture_session_capture_callbacks.onCaptureBufferLost = 0;
        // 重复不断地进行捕获图像
        ACameraCaptureSession_setRepeatingRequest(capture_session, &camera_capture_session_capture_callbacks, 1, &capture_request, nullptr);
    }
    return 0;
}

void NdkCamera::close()
{
    __android_log_print(ANDROID_LOG_WARN, "NdkCamera", "close");

    if (capture_session)
    {
        ACameraCaptureSession_stopRepeating(capture_session);
        ACameraCaptureSession_close(capture_session);
        capture_session = 0;
    }

    if (camera_device)
    {
        ACameraDevice_close(camera_device);
        camera_device = 0;
    }

    if (capture_session_output_container)
    {
        ACaptureSessionOutputContainer_free(capture_session_output_container);
        capture_session_output_container = 0;
    }

    if (capture_session_output)
    {
        ACaptureSessionOutput_free(capture_session_output);
        capture_session_output = 0;
    }

    if (capture_request)
    {
        ACaptureRequest_free(capture_request);
        capture_request = 0;
    }

    if (image_reader_target)
    {
        ACameraOutputTarget_free(image_reader_target);
        image_reader_target = 0;
    }

    if (camera_manager)
    {
        ACameraManager_delete(camera_manager);
        camera_manager = 0;
    }
}

bool NdkCamera::setResolution(int width, int height)
{
    __android_log_print(ANDROID_LOG_INFO, "NdkCamera", "setResolution %dx%d", width, height);

    // 先关闭相机会话
    if (capture_session)
    {
        ACameraCaptureSession_stopRepeating(capture_session);
        ACameraCaptureSession_close(capture_session);
        capture_session = 0;
    }

    // 释放旧的ImageReader和Surface
    if (image_reader)
    {
        AImageReader_delete(image_reader);
        image_reader = 0;
    }

    if (image_reader_surface)
    {
        ANativeWindow_release(image_reader_surface);
        image_reader_surface = 0;
    }

    if (image_reader_target)
    {
        ACameraOutputTarget_free(image_reader_target);
        image_reader_target = 0;
    }

    if (capture_session_output)
    {
        ACaptureSessionOutput_free(capture_session_output);
        capture_session_output = 0;
    }

    if (capture_session_output_container)
    {
        ACaptureSessionOutputContainer_free(capture_session_output_container);
        capture_session_output_container = 0;
    }

    if (capture_request)
    {
        ACaptureRequest_free(capture_request);
        capture_request = 0;
    }

    // 创建新的ImageReader
    media_status_t status = AImageReader_new(width, height, AIMAGE_FORMAT_YUV_420_888, 2, &image_reader);
    if (status != AMEDIA_OK)
    {
        __android_log_print(ANDROID_LOG_ERROR, "NdkCamera", "Failed to create AImageReader: %d", status);
        return false;
    }

    // 设置监听器
    AImageReader_ImageListener listener;
    listener.context = this;
    listener.onImageAvailable = onImageAvailable;
    AImageReader_setImageListener(image_reader, &listener);

    // 获取新的Surface
    AImageReader_getWindow(image_reader, &image_reader_surface);
    ANativeWindow_acquire(image_reader_surface);

    // 重新创建捕获会话
    if (camera_device)
    {
        // 创建捕获请求 - 使用TEMPLATE_RECORD而不是TEMPLATE_PREVIEW以获得更高分辨率支持
        ACameraDevice_createCaptureRequest(camera_device, TEMPLATE_PREVIEW, &capture_request);
        ACameraOutputTarget_create(image_reader_surface, &image_reader_target);
        ACaptureRequest_addTarget(capture_request, image_reader_target);

        // 创建捕获会话
        ACameraCaptureSession_stateCallbacks session_callbacks;
        session_callbacks.context = this;
        session_callbacks.onActive = onSessionActive;
        session_callbacks.onReady = onSessionReady;
        session_callbacks.onClosed = onSessionClosed;

        ACaptureSessionOutputContainer_create(&capture_session_output_container);
        ACaptureSessionOutput_create(image_reader_surface, &capture_session_output);
        ACaptureSessionOutputContainer_add(capture_session_output_container, capture_session_output);

        ACameraDevice_createCaptureSession(camera_device, capture_session_output_container, &session_callbacks, &capture_session);

        // 设置重复捕获请求
        ACameraCaptureSession_captureCallbacks capture_callbacks;
        capture_callbacks.context = this;
        capture_callbacks.onCaptureStarted = 0;
        capture_callbacks.onCaptureProgressed = 0;
        capture_callbacks.onCaptureCompleted = onCaptureCompleted;
        capture_callbacks.onCaptureFailed = onCaptureFailed;
        capture_callbacks.onCaptureSequenceCompleted = onCaptureSequenceCompleted;
        capture_callbacks.onCaptureSequenceAborted = onCaptureSequenceAborted;
        capture_callbacks.onCaptureBufferLost = 0;

        ACameraCaptureSession_setRepeatingRequest(capture_session, &capture_callbacks, 1, &capture_request, nullptr);
    }

    return true;
}

void NdkCamera::on_image(const cv::Mat& rgb) const
{
}

// 将NV21转化为RGB
void NdkCamera::on_image(const unsigned char* nv21, int nv21_width, int nv21_height) const
{
    int w = 0;
    int h = 0;
    int rotate_type = 0;
    {
        if (camera_orientation == 0)
        {
            w = nv21_width;
            h = nv21_height;
            rotate_type = camera_facing == 0 ? 2 : 1;
        }
        if (camera_orientation == 90)
        {
            w = nv21_height;
            h = nv21_width;
            rotate_type = camera_facing == 0 ? 5 : 6;
        }
        if (camera_orientation == 180)
        {
            w = nv21_width;
            h = nv21_height;
            rotate_type = camera_facing == 0 ? 4 : 3;
        }
        if (camera_orientation == 270)
        {
            w = nv21_height;
            h = nv21_width;
            rotate_type = camera_facing == 0 ? 7 : 8;
        }
    }
    cv::Mat nv21_rotated(h + h / 2, w, CV_8UC1);
    ncnn::kanna_rotate_yuv420sp(nv21, nv21_width, nv21_height, nv21_rotated.data, w, h, rotate_type);

    cv::Mat rgb(h, w, CV_8UC3); 
    ncnn::yuv420sp2rgb(nv21_rotated.data, w, h, rgb.data);

    on_image(rgb);
}

static const int NDKCAMERAWINDOW_ID = 233;

static void* onImageProcess(void* args)
{
    NdkCameraWindow* self = (NdkCameraWindow*)args;
    self->proc_thread_loop();
    return 0;
}
// 惰性创建，在构造函数内不创建事件队列
NdkCameraWindow::NdkCameraWindow() : NdkCamera()
{
    sensor_manager = 0;
    sensor_event_queue = 0;
    accelerometer_sensor = 0;
    win = 0;
    accelerometer_orientation = 0;
    sensor_manager = ASensorManager_getInstance();
    accelerometer_sensor = ASensorManager_getDefaultSensor(sensor_manager, ASENSOR_TYPE_ACCELEROMETER); // 函数返回一个加速度传感器的指针
    
    proc_exiting = false; // 线程退出标志
    proc_thread = new ncnn::Thread(onImageProcess,(void*)this); // 创建一个新的线程，把this传给onImageProcess
}

NdkCameraWindow::~NdkCameraWindow()
{
    if (accelerometer_sensor)
    {
        ASensorEventQueue_disableSensor(sensor_event_queue, accelerometer_sensor);
        accelerometer_sensor = 0;
    }

    if (sensor_event_queue)
    {
        ASensorManager_destroyEventQueue(sensor_manager, sensor_event_queue);
        sensor_event_queue = 0;
    }

    if (win)
    {
        ANativeWindow_release(win);
    }
}

void NdkCameraWindow::set_window(ANativeWindow* _win)
{
    if (win)
    {
        ANativeWindow_release(win);
    }

    win = _win;
    ANativeWindow_acquire(win);
}

void NdkCameraWindow::on_image_render(cv::Mat& rgb) const
{
}

void NdkCameraWindow::on_image(const unsigned char* nv21, int nv21_width, int nv21_height) const
{
    {
        if (!sensor_event_queue)
        {
            sensor_event_queue = ASensorManager_createEventQueue(sensor_manager, ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS), 
                                 NDKCAMERAWINDOW_ID, 0, 0);  
            ASensorEventQueue_enableSensor(sensor_event_queue, accelerometer_sensor);  // 启用加速度计，这是独立于线程的事件队列
        }

        int id = ALooper_pollOnce(0, 0, 0, 0); // 非阻塞地检查事件队列里有没有新事件
        if (id == NDKCAMERAWINDOW_ID)
        {
            ASensorEvent e[8];
            ssize_t num_event = 0;
            while (ASensorEventQueue_hasEvents(sensor_event_queue) == 1)
            {
                num_event = ASensorEventQueue_getEvents(sensor_event_queue, e, 8); // 从队列中取出8个事件，放入e数组，num_event会被更新为实际取出来的事件数量
                if (num_event < 0)
                    break;
            }
            if (num_event > 0)
            {   // 只关心最新的事件
                float acceleration_x = e[num_event - 1].acceleration.x;
                float acceleration_y = e[num_event - 1].acceleration.y;
                float acceleration_z = e[num_event - 1].acceleration.z;

                if (acceleration_y > 7) // 竖屏
                {
                    accelerometer_orientation = 0;
                }
                if (acceleration_x < -7) // 向右横屏
                {
                    accelerometer_orientation = 90;
                }
                if (acceleration_y < -7) // 倒置
                {
                    accelerometer_orientation = 180;
                }
                if (acceleration_x > 7) // 向左横屏
                {
                    accelerometer_orientation = 270;
                }
            }
        }
    }

    // roi裁剪和旋转nv21
    int nv21_roi_x = 0;
    int nv21_roi_y = 0;
    int nv21_roi_w = 0;
    int nv21_roi_h = 0;
    int roi_x = 0;
    int roi_y = 0;
    int roi_w = 0;
    int roi_h = 0;
    int rotate_type = 0;
    int render_w = 0;
    int render_h = 0;
    int render_rotate_type = 0;
    {  
        // 获取手机屏幕的物体宽度/高度
        int win_w = ANativeWindow_getWidth(win);
        int win_h = ANativeWindow_getHeight(win);

        if (accelerometer_orientation == 90 || accelerometer_orientation == 270)
        {
            std::swap(win_w, win_h);
        }
        const int final_orientation = (camera_orientation + accelerometer_orientation) % 360;
        if (final_orientation == 0 || final_orientation == 180)
        {
            if (win_w * nv21_height > win_h * nv21_width)  // 屏幕宽高比和摄像头图像宽高比比较(win_w / win_h) > (nv21_width / nv21_height)
            {
                roi_w = nv21_width;
                roi_h = (nv21_width * win_h / win_w) / 2 * 2;
                roi_x = 0;
                roi_y = ((nv21_height - roi_h) / 2) / 2 * 2;
            }
            else
            {
                roi_h = nv21_height;
                roi_w = (nv21_height * win_w / win_h) / 2 * 2;
                roi_x = ((nv21_width - roi_w) / 2) / 2 * 2;
                roi_y = 0;
            }
            nv21_roi_x = roi_x;
            nv21_roi_y = roi_y;
            nv21_roi_w = roi_w;
            nv21_roi_h = roi_h;
        }
        if (final_orientation == 90 || final_orientation == 270)
        {
            if (win_w * nv21_width > win_h * nv21_height)
            {
                roi_w = nv21_height;
                roi_h = (nv21_height * win_h / win_w) / 2 * 2;
                roi_x = 0;
                roi_y = ((nv21_width - roi_h) / 2) / 2 * 2;
            }
            else
            {
                roi_h = nv21_width;
                roi_w = (nv21_width * win_w / win_h) / 2 * 2;
                roi_x = ((nv21_height - roi_w) / 2) / 2 * 2;
                roi_y = 0;
            }

            nv21_roi_x = roi_y;
            nv21_roi_y = roi_x;
            nv21_roi_w = roi_h;
            nv21_roi_h = roi_w;
        }

        if (camera_facing == 0)
        {
            if (camera_orientation == 0 && accelerometer_orientation == 0)
            {
                rotate_type = 2;
            }
            if (camera_orientation == 0 && accelerometer_orientation == 90)
            {
                rotate_type = 7;
            }
            if (camera_orientation == 0 && accelerometer_orientation == 180)
            {
                rotate_type = 4;
            }
            if (camera_orientation == 0 && accelerometer_orientation == 270)
            {
                rotate_type = 5;
            }
            if (camera_orientation == 90 && accelerometer_orientation == 0)
            {
                rotate_type = 5;
            }
            if (camera_orientation == 90 && accelerometer_orientation == 90)
            {
                rotate_type = 2;
            }
            if (camera_orientation == 90 && accelerometer_orientation == 180)
            {
                rotate_type = 7;
            }
            if (camera_orientation == 90 && accelerometer_orientation == 270)
            {
                rotate_type = 4;
            }
            if (camera_orientation == 180 && accelerometer_orientation == 0)
            {
                rotate_type = 4;
            }
            if (camera_orientation == 180 && accelerometer_orientation == 90)
            {
                rotate_type = 5;
            }
            if (camera_orientation == 180 && accelerometer_orientation == 180)
            {
                rotate_type = 2;
            }
            if (camera_orientation == 180 && accelerometer_orientation == 270)
            {
                rotate_type = 7;
            }
            if (camera_orientation == 270 && accelerometer_orientation == 0)
            {
                rotate_type = 7;
            }
            if (camera_orientation == 270 && accelerometer_orientation == 90)
            {
                rotate_type = 4;
            }
            if (camera_orientation == 270 && accelerometer_orientation == 180)
            {
                rotate_type = 5;
            }
            if (camera_orientation == 270 && accelerometer_orientation == 270)
            {
                rotate_type = 2;
            }
        }
        else
        {
            if (final_orientation == 0)
            {
                rotate_type = 1;
            }
            if (final_orientation == 90)
            {
                rotate_type = 6;
            }
            if (final_orientation == 180)
            {
                rotate_type = 3;
            }
            if (final_orientation == 270)
            {
                rotate_type = 8;
            }
        }

        if (accelerometer_orientation == 0)
        {
            render_w = roi_w;
            render_h = roi_h;
            render_rotate_type = 1;
        }
        if (accelerometer_orientation == 90)
        {
            render_w = roi_h;
            render_h = roi_w;
            render_rotate_type = 8;
        }
        if (accelerometer_orientation == 180)
        {
            render_w = roi_w;
            render_h = roi_h;
            render_rotate_type = 3;
        }
        if (accelerometer_orientation == 270)
        {
            render_w = roi_h;
            render_h = roi_w;
            render_rotate_type = 6;
        }
    }

    // crop and rotate nv21
    cv::Mat nv21_croprotated(roi_h + roi_h / 2, roi_w, CV_8UC1);
    {
        const unsigned char* srcY = nv21 + nv21_roi_y * nv21_width + nv21_roi_x;
        unsigned char* dstY = nv21_croprotated.data;
        ncnn::kanna_rotate_c1(srcY, nv21_roi_w, nv21_roi_h, nv21_width, dstY, roi_w, roi_h, roi_w, rotate_type);

        const unsigned char* srcUV = nv21 + nv21_width * nv21_height + nv21_roi_y * nv21_width / 2 + nv21_roi_x;
        unsigned char* dstUV = nv21_croprotated.data + roi_w * roi_h;
        ncnn::kanna_rotate_c2(srcUV, nv21_roi_w / 2, nv21_roi_h / 2, nv21_width, dstUV, roi_w / 2, roi_h / 2, roi_w, rotate_type);
    }

    // 传给yolo模型的图像数据
    cv::Mat rgb(roi_h, roi_w, CV_8UC3);
    ncnn::yuv420sp2rgb(nv21_croprotated.data, roi_w, roi_h, rgb.data);

    // 取最新帧
    {
        ncnn::MutexLockGuard g(proc_lock);   // 上锁，保护共享数据

        latest_rgb = rgb;
        latest_render_rotate_type = render_rotate_type;

        proc_condition.signal();   // 唤醒后台线程
    }
}

void NdkCameraWindow::proc_thread_loop()
{
    while (!proc_exiting)
    {
        cv::Mat rgb;
        int render_rotate_type;
        {
            ncnn::MutexLockGuard g(proc_lock);

            while (latest_rgb.empty())
            {
                proc_condition.wait(proc_lock);
            }

            rgb = latest_rgb;
            render_rotate_type = latest_render_rotate_type;

            proc_condition.signal();
        }

        on_image_render(rgb); // 送给YOLO模型推理

        // render to window
        const int roi_w = rgb.cols;
        const int roi_h = rgb.rows;
        int render_w = roi_w;
        int render_h = roi_h;
        if (render_rotate_type == 8 || render_rotate_type == 6)
        {
            render_w = roi_h;
            render_h = roi_w;
        }

        // rotate to native window orientation
        cv::Mat rgb_render(render_h, render_w, CV_8UC3);
        ncnn::kanna_rotate_c3(rgb.data, roi_w, roi_h, rgb_render.data, render_w, render_h, render_rotate_type);
        // 拉伸或压缩图像
        ANativeWindow_setBuffersGeometry(win, render_w, render_h, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);

        ANativeWindow_Buffer buf;
        ANativeWindow_lock(win, &buf, NULL);

        // scale to target size
        if (buf.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM || buf.format == AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM)
        {
            for (int y = 0; y < render_h; y++)
            {
                const unsigned char* ptr = rgb_render.ptr<const unsigned char>(y);
                unsigned char* outptr = (unsigned char*)buf.bits + buf.stride * 4 * y;

                int x = 0;
#if __ARM_NEON
                for (; x + 7 < render_w; x += 8)
                {
                    uint8x8x3_t _rgb = vld3_u8(ptr);
                    uint8x8x4_t _rgba;
                    _rgba.val[0] = _rgb.val[0];
                    _rgba.val[1] = _rgb.val[1];
                    _rgba.val[2] = _rgb.val[2];
                    _rgba.val[3] = vdup_n_u8(255);
                    vst4_u8(outptr, _rgba);

                    ptr += 24;
                    outptr += 32;
                }
#endif // __ARM_NEON
                for (; x < render_w; x++)
                {
                    outptr[0] = ptr[0];
                    outptr[1] = ptr[1];
                    outptr[2] = ptr[2];
                    outptr[3] = 255;

                    ptr += 3;
                    outptr += 4;
                }
            }
        }

        ANativeWindow_unlockAndPost(win);
    }
}

bool NdkCameraWindow::getCurrentFrame(cv::Mat& rgb) const
{
    ncnn::MutexLockGuard g(proc_lock);

    if (latest_rgb.empty()) {
        return false;
    }

    rgb = latest_rgb.clone();
    return true;
}
