# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## 项目概述

Android YOLOv8目标检测应用，使用腾讯NCNN框架实现移动端神经网络推理。支持实时摄像头物体检测，具备隐私保护功能（人脸模糊处理）和拍照保存功能。

## 常用开发命令

### 构建和运行
```bash
# 清理构建
./gradlew clean

# 构建调试APK
./gradlew assembleDebug

# 构建发布APK
./gradlew assembleRelease

# 安装到设备
./gradlew installDebug

# 查看日志
adb logcat | grep ncnn

# 启动应用
adb shell am start -n com.tencent.yolov8ncnn/.MainActivity
```

### 原生代码调试
```bash
# 验证原生构建
./gradlew externalNativeBuildDebug

# 构建特定架构
./gradlew assembleDebug -Pandroid.injected.build.abi=arm64-v8a
```

## 架构设计

### 三层架构
1. **Java层** (`app/src/main/java/com/tencent/yolov8ncnn/`)
   - `MainActivity.java`: UI管理、权限控制、相机生命周期
   - `Yolov8Ncnn.java`: JNI接口封装

2. **JNI桥接层** (`app/src/main/jni/`)
   - `yolov8ncnn.cpp`: JNI实现、相机控制、渲染管线
   - `yolo.h/cpp`: YOLOv8模型推理核心
   - `ndkcamera.h/cpp`: Android NDK Camera2封装

3. **原生库层**
   - NCNN: 神经网络推理框架
   - OpenCV: 图像处理
   - Android NDK: 相机和图形接口

### 关键设计模式
- **双缓冲机制**: 相机帧获取和推理分离
- **多线程架构**: 独立渲染线程，避免UI阻塞
- **互斥锁保护**: 全局YOLO模型指针的线程安全访问
- **动态分辨率**: 支持720P/1080P/2K/4K切换

## 核心功能实现

### 模型加载流程
1. Java层调用`loadModel()`传入模型ID和CPU/GPU选择
2. JNI层解析模型参数（输入尺寸、均值、归一化）
3. 创建YOLO对象并加载NCNN模型文件
4. 互斥锁保护模型指针更新

### 相机管线流程
1. `openCamera()`设置分辨率和相机方向
2. `setOutputWindow()`绑定SurfaceView
3. `on_image_render()`回调处理每帧图像
4. 根据推理开关决定是否执行检测
5. 绘制检测结果和FPS信息

### 拍照功能实现
1. `capturePhoto()`获取当前帧Mat
2. 执行推理（如果模型已加载且推理开启）
3. 将Mat转换为Android Bitmap
4. 保存到系统相册

## 性能优化要点

### 模型优化
- 使用NCNN的FP16存储和计算
- 启用GPU Vulkan加速（设备支持时）
- 设置合适的OpenMP线程数

### 相机优化
- 选择合适的预览分辨率
- 使用YUV420SP格式减少内存拷贝
- 硬件加速的图像格式转换

### 内存管理
- 重用cv::Mat对象避免频繁分配
- 使用NCNN的blob内存池
- 及时释放Bitmap资源

## 重要配置

### 模型参数配置位置
- 模型数组: `yolov8ncnn.cpp:229-250`
- 输入尺寸: `target_sizes`数组
- 预处理参数: `mean_vals`和`norm_vals`
- 类别定义: `yolo.cpp:370-372`

### 分辨率配置
```cpp
enum CameraResolution {
    RESOLUTION_720P = 0,   // 1280x720
    RESOLUTION_1080P = 1,  // 1920x1080
    RESOLUTION_2K = 2,     // 2560x1440
    RESOLUTION_4K = 3      // 3840x2160
};
```

### 推理控制
- 全局推理开关: `g_inference_enabled`
- 模型指针保护: `ncnn::Mutex lock`
- FPS计算: 基于10帧平均的滑动窗口

## 开发注意事项

### 依赖库路径配置
确保在`CMakeLists.txt`中正确设置：
- OpenCV路径: `opencv-4.5.1-android-sdk/sdk/native/jni`
- NCNN路径: `ncnn-20240410-android-vulkan/${ANDROID_ABI}/lib/cmake/ncnn`

### 权限要求
- 相机权限: `android.permission.CAMERA`
- 存储权限: `android.permission.WRITE_EXTERNAL_STORAGE`
- 最低SDK版本: 24 (Android 7.0)

### 已知限制
- 需要HAL3相机接口，老旧设备可能不支持
- GPU加速在某些设备上可能不稳定
- 大型模型在低端设备上可能内存不足
- 暗光环境下FPS会因曝光时间增加而降低