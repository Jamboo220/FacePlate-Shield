// Tencent is pleased to support the open source community by making ncnn available.
//
// Copyright (C) 2021 THL A29 Limited, a Tencent company. All rights reserved.
//
// Licensed under the BSD 3-Clause License (the "License"); you may not use this file except
// in compliance with the License. You may obtain a copy of the License at
//
// https://opensource.org/licenses/BSD-3-Clause
//
// Unless required by applicable law or agreed to in writing, software distributed
// under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
// CONDITIONS OF ANY KIND, either express or implied. See the License for the
// specific language governing permissions and limitations under the License.

#include <android/asset_manager_jni.h>
#include <android/native_window_jni.h>
#include <android/native_window.h>
#include <android/bitmap.h>

#include <android/log.h>

#include <jni.h>

#include <string>
#include <vector>

#include <platform.h>
#include <benchmark.h> //用来计时

#include "yolo.h"// 模型封装

#include "ndkcamera.h" //相机封装

#include <opencv2/core/core.hpp>
#include <opencv2/imgproc/imgproc.hpp>

#if __ARM_NEON
#include <arm_neon.h>
#endif // __ARM_NEON

static int draw_unsupported(cv::Mat& rgb)
{
    const char text[] = "unsupported";

    int baseLine = 0;
    cv::Size label_size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 1.5, 2, &baseLine); //参数：文本，字体，字号，线宽，基线到下方的额外距离

    int y = (rgb.rows - label_size.height) / 2;
    int x = (rgb.cols - label_size.width) / 2;

    cv::rectangle(rgb, cv::Rect(cv::Point(x, y), cv::Size(label_size.width, label_size.height + baseLine)),
                    cv::Scalar(255, 255, 255), -1);  //绘制一个白色矩形作为背景

    cv::putText(rgb, text, cv::Point(x, y + label_size.height),
                cv::FONT_HERSHEY_SIMPLEX, 1.5, cv::Scalar(0, 0, 0));

    return 0;
}

static int draw_fps(cv::Mat& rgb)
{
    double start_time = ncnn::get_current_time();
    // 计算10帧平均FPS
    float avg_fps = 0.f;
    {
        static double t0 = 0.f;
        static float fps_history[10] = {0.f};

        double t1 = ncnn::get_current_time();  //获取当前时间戳，单位是ms
        if (t0 == 0.f)
        {
            t0 = t1;
            return 0;
        }

        float fps = 1000.f / (t1 - t0);
        t0 = t1;

        for (int i = 9; i >= 1; i--)
        {
            fps_history[i] = fps_history[i - 1];
        }
        fps_history[0] = fps;

        if (fps_history[9] == 0.f)
        {
            return 0;
        }

        for (int i = 0; i < 10; i++)
        {
            avg_fps += fps_history[i];
        }
        avg_fps /= 10.f;
        __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "avg_fps: %.2f", avg_fps);
    }

    char text[32];
    sprintf(text, "FPS=%.2f", avg_fps); //将avg_fps格式化为字符串，保留两位小数

    int baseLine = 0;
    cv::Size label_size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX,1.5,2, &baseLine);

    int y = 0;
    int x = rgb.cols - label_size.width;

    cv::rectangle(rgb, cv::Rect(cv::Point(x, y), cv::Size(label_size.width, label_size.height + baseLine)),
                  cv::Scalar(255, 255, 255), -1);

    cv::putText(rgb, text, cv::Point(x, y + label_size.height),
                cv::FONT_HERSHEY_SIMPLEX,1.5, cv::Scalar(0, 0, 0),2);

    double end_time = ncnn::get_current_time();
    // __android_log_print(ANDROID_LOG_DEBUG, "NcnnPower", "draw_fps: %.2f ms", end_time - start_time);
    return 0;
}

static Yolo* g_yolo = 0;// 全局唯一 YOLO 模型指针（初始为空）针
static ncnn::Mutex lock;// 全局互斥锁，用来保护 g_yolo
bool g_inference_enabled = false;  // 推理开关状态，默认为是（改为非static，让头文件可以访问)

// 分辨率枚举定义
enum CameraResolution {
    RESOLUTION_720P = 0,   // 1280x720
    RESOLUTION_1080P = 1,  // 1920x1080
    RESOLUTION_2K = 2,     // 2560x1440
    RESOLUTION_4K = 3      // 3840x2160
};

static int g_current_resolution = RESOLUTION_1080P; // 默认1080P

// 获取分辨率对应的宽高
static void getResolutionDimensions(int resolution, int* width, int* height) {
    switch (resolution) {
        case RESOLUTION_720P:
            *width = 1280;
            *height = 720;
            break;
        case RESOLUTION_1080P:
            *width = 1920;
            *height = 1080;
            break;
        case RESOLUTION_2K:
            *width = 2560;
            *height = 1440;
            break;
        case RESOLUTION_4K:
            *width = 3840;
            *height = 2160;
            break;
        default:
            *width = 1920;
            *height = 1080;
            break;
    }
}

class MyNdkCamera : public NdkCameraWindow   //继承自NdkCameraWindow
{
public:
    virtual void on_image_render(cv::Mat& rgb) const;  //重写虚函数
};

void MyNdkCamera::on_image_render(cv::Mat& rgb) const   //这是一个回调函数，当相机传来每一帧的图像就调用一次
{
     // 互斥锁
     {
         ncnn::MutexLockGuard g(lock);

         if (g_yolo && g_inference_enabled)
         {
             std::vector<Object> objects;  // 定义一个Object结构体，变量名为objects，空的容器
             g_yolo->detect(rgb, objects);

             g_yolo->draw(rgb, objects);
         }
         else if (!g_yolo && g_inference_enabled)
         {
             draw_unsupported(rgb);
         }
         else
         {

         }
     }
     draw_fps(rgb);
}

static MyNdkCamera* g_camera = 0;

//  JNI系统期望的是标准的C风格的函数
extern "C" 
{

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* reserved)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "JNI_OnLoad"); 

    g_camera = new MyNdkCamera;

    return JNI_VERSION_1_4;
}

JNIEXPORT void JNI_OnUnload(JavaVM* vm, void* reserved)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "JNI_OnUnload");

    {
        ncnn::MutexLockGuard g(lock);

        delete g_yolo;
        g_yolo = 0;
    }

    delete g_camera;
    g_camera = 0;
}


JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_loadModel(JNIEnv* env, jobject thiz, jobject assetManager, jint modelid, jint cpugpu)
{
    if (modelid < 0 || modelid > 6 || cpugpu < 0 || cpugpu > 1)
    {
        return JNI_FALSE;
    }

    AAssetManager* mgr = AAssetManager_fromJava(env, assetManager); //将Java的assetManager转换为C++的AAssetManager

    const char* modeltypes[] =
    {
        "SafeDetect",
        "best",
    };

    const int target_sizes[][2] =
    {
        {960,544}
    };

    const float mean_vals[][3] =    //BGR通道的均值(ImageNet数据集的标准均值)
    {
        {103.53f, 116.28f, 123.675f},
        {103.53f, 116.28f, 123.675f},
    };

    const float norm_vals[][3] =    //将像素值由[0,255]归一化到[0,1]
    {
        { 1 / 255.f, 1 / 255.f, 1 / 255.f },
        { 1 / 255.f, 1 / 255.f, 1 / 255.f },
    };

    const char* modeltype = modeltypes[(int)modelid];
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "loadModel: %s", modeltype);
    int target_w = target_sizes[(int)modelid][0];
    int target_h = target_sizes[(int)modelid][1];
    bool use_gpu = (int)cpugpu == 1;

     {
         ncnn::MutexLockGuard g(lock);

         if (use_gpu && ncnn::get_gpu_count() == 0)  //如果用户选择GPU，但设备不支持GPU则清理对象(ncnn::get_gpu_count返回当前设备vulkan的数目)
         {
             delete g_yolo;
             g_yolo = 0;
         }
         else
         {
             if (!g_yolo)
                 g_yolo = new Yolo;
             g_yolo->load(mgr, modeltype, target_w, target_h, mean_vals[(int)modelid], norm_vals[(int)modelid], use_gpu);
         }
     }

    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_openCamera(JNIEnv* env, jobject thiz, jint facing)
{
    if (facing < 0 || facing > 1)
        return JNI_FALSE;

    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "openCamera %d", facing);

    // 获取当前分辨率
    int width, height;
    {
        ncnn::MutexLockGuard g(lock);
        getResolutionDimensions(g_current_resolution, &width, &height);
    }

    // 先设置分辨率
    g_camera->setResolution(width, height);
    
    // 再打开相机
    g_camera->open((int)facing);

    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_closeCamera(JNIEnv* env, jobject thiz)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "closeCamera");

    g_camera->close();

    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_setOutputWindow(JNIEnv* env, jobject thiz, jobject surface)
{
    ANativeWindow* win = ANativeWindow_fromSurface(env, surface); //将Java层的Surface与C++层的win绑定在一起

    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "setOutputWindow %p", win);

    g_camera->set_window(win); // 将图像信息渲染到win窗口

    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_setInferenceEnabled(JNIEnv* env, jobject thiz, jboolean enabled)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "setInferenceEnabled: %s", enabled ? "true" : "false");

    {
        ncnn::MutexLockGuard g(lock);
        g_inference_enabled = enabled;
    }

    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_setCameraResolution(JNIEnv* env, jobject thiz, jint resolution)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "setCameraResolution: %d", resolution);

    if (resolution < 0 || resolution > 3)
        return JNI_FALSE;

    {
        ncnn::MutexLockGuard g(lock);
        g_current_resolution = resolution;
    }

    return JNI_TRUE;
}

JNIEXPORT jobject JNICALL Java_com_tencent_yolov8ncnn_Yolov8Ncnn_capturePhoto(JNIEnv* env, jobject thiz)
{
    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto");
    
    if (!g_camera) {
        __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: camera not ready");
        return NULL;
    }

    // 获取当前帧
    cv::Mat rgb;
    if (!g_camera->getCurrentFrame(rgb)) {
        __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: failed to get current frame");
        return NULL;
    }

    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: got frame, cols=%d, rows=%d, empty=%d", 
                        rgb.cols, rgb.rows, rgb.empty());

    // 对当前帧进行推理（如果模型已加载且推理开启）
    if (g_yolo && g_inference_enabled) {
        std::vector<Object> objects;
        g_yolo->detect(rgb, objects);
        g_yolo->draw(rgb, objects);
     // draw_fps(rgb);
        __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: inference performed");
    } else {
        __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: no inference, g_yolo=%p, g_inference_enabled=%d", 
                            g_yolo, g_inference_enabled);
    }

    // 创建Android Bitmap
    jobject bitmap = NULL;
    AndroidBitmapInfo info;
    void* pixels = NULL;

    int width = rgb.cols;
    int height = rgb.rows;

    // 创建ARGB_8888格式的Bitmap
    jclass bitmapCls = env->FindClass("android/graphics/Bitmap");
    jmethodID createBitmapMethod = env->GetStaticMethodID(bitmapCls, "createBitmap", "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
    jclass configCls = env->FindClass("android/graphics/Bitmap$Config");
    jfieldID argb8888Field = env->GetStaticFieldID(configCls, "ARGB_8888", "Landroid/graphics/Bitmap$Config;");
    jobject config = env->GetStaticObjectField(configCls, argb8888Field);
    bitmap = env->CallStaticObjectMethod(bitmapCls, createBitmapMethod, width, height, config);

    if (bitmap) {
        // 锁定Bitmap像素
        if (AndroidBitmap_lockPixels(env, bitmap, &pixels) >= 0) {
            // 将OpenCV Mat转换为ARGB格式
            cv::Mat argb;
            cv::cvtColor(rgb, argb, cv::COLOR_RGB2RGBA);
            
            // 复制像素数据
            memcpy(pixels, argb.data, width * height * 4);
            
            // 解锁Bitmap像素
            AndroidBitmap_unlockPixels(env, bitmap);
        }
    }

    env->DeleteLocalRef(bitmapCls);
    env->DeleteLocalRef(configCls);
    env->DeleteLocalRef(config);

    __android_log_print(ANDROID_LOG_DEBUG, "ncnn", "capturePhoto: success");
    return bitmap;
}


}
