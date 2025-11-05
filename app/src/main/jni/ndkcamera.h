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

#ifndef NDKCAMERA_H
#define NDKCAMERA_H

#include <android/looper.h>
#include <android/native_window.h>
#include <android/sensor.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImageReader.h>

#include <opencv2/core/core.hpp>
#include <queue>

// ncnn header
#include <platform.h>

class NdkCamera
{
public:
    NdkCamera();
    virtual ~NdkCamera();

    // facing 0=front 1=back
    int open(int camera_facing = 0);
    void close();
    
    // 设置相机分辨率并重建AImageReader
    bool setResolution(int width, int height);

    virtual void on_image(const cv::Mat& rgb) const;
    virtual void on_image(const unsigned char* nv21, int nv21_width, int nv21_height) const;

public:
    int camera_facing;
    int camera_orientation;

private:
    ACameraManager* camera_manager; // 相机管理器
    ACameraDevice* camera_device;   // 相机设备
    AImageReader* image_reader;     // 图像读取器，接受特定格式和尺寸的图像，提供回调函数onImageAvailable
    ANativeWindow* image_reader_surface;    // 原生窗口/表面，告诉相机应该把图像渲染到哪里
    ACameraOutputTarget* image_reader_target; // 相机输出目标
    ACaptureRequest* capture_request; // 捕捉请求，定义了一次完整的拍摄参数
    ACaptureSessionOutputContainer* capture_session_output_container; // 一个捕获会话的目标清单
    ACaptureSessionOutput* capture_session_output;
    ACameraCaptureSession* capture_session;
};

class NdkCameraWindow : public NdkCamera
{
public:
    NdkCameraWindow();
    virtual ~NdkCameraWindow();

    void set_window(ANativeWindow* win);
    virtual void on_image_render(cv::Mat& rgb) const;
    virtual void on_image(const unsigned char* nv21, int nv21_width, int nv21_height) const;

public:
    void proc_thread_loop();  
      
public:
    mutable int accelerometer_orientation;

private:
    ASensorManager* sensor_manager;
    mutable ASensorEventQueue* sensor_event_queue;
    const ASensor* accelerometer_sensor;
    ANativeWindow* win;

    // 推理渲染线程参数
    mutable cv::Mat latest_rgb;
    mutable int latest_render_rotate_type;
    mutable ncnn::Mutex proc_lock;
    mutable ncnn::ConditionVariable proc_condition;
    
    // 拍照专用缓冲区（双缓冲机制）
    mutable cv::Mat capture_buffer;
    mutable bool capture_buffer_updated;

public:
    bool getCurrentFrame(cv::Mat& rgb) const;
    bool proc_exiting;
    ncnn::Thread* proc_thread;
};

#endif // NDKCAMERA_H
