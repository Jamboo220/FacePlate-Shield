# README.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## 项目概述

Android YOLOv8目标检测应用，使用腾讯NCNN框架实现移动端神经网络推理。应用使用Android NDK Camera2 API进行实时摄像头处理，支持CPU/GPU加速选项。

## 架构组成

### 核心组件
- **Java层** (`app/src/main/java/`)
  - `MainActivity.java`: 主UI、相机权限、Surface生命周期管理
  - `Yolov8Ncnn.java`: JNI接口封装

- **原生层** (`app/src/main/jni/`)
  - `yolov8ncnn.cpp`: JNI桥接、相机控制、渲染管线
  - `yolo.h/cpp`: 使用NCNN实现YOLOv8模型推理
  - `ndkcamera.h/cpp`: Android NDK Camera2接口封装
  - `CMakeLists.txt`: 原生代码构建配置

- **模型资源** (`app/src/main/assets/`)
  - YOLOv8模型：detect、nano、small变体(.bin/.param文件对)

### 构建系统
- **Android Gradle插件** 支持NDK
- **CMake** 用于原生代码编译
- **依赖库**: NCNN(Vulkan支持)、OpenCV-mobile

## 常用命令

### 环境设置
```bash
# 下载并解压依赖库
# 1. NCNN Android Vulkan版 https://github.com/Tencent/ncnn/releases
# 2. OpenCV-mobile https://github.com/nihui/opencv-mobile
# 解压到 app/src/main/jni/ 并在CMakeLists.txt中更新路径
```

### 构建与运行
```bash
# 清理构建
./gradlew clean

# 构建调试APK
./gradlew assembleDebug

# 构建发布APK
./gradlew assembleRelease

# 安装到连接设备
./gradlew installDebug

# 构建特定ABI
./gradlew assembleDebug -Pandroid.injected.build.abi=arm64-v8a

# 检查原生构建
./gradlew externalNativeBuildDebug
```

### 测试
```bash
# 安装并运行
./gradlew installDebug
adb shell am start -n com.tencent.yolov8ncnn/.MainActivity

# 查看日志
adb logcat | grep ncnn
```

## 关键集成点

### 模型加载
- 通过assets加载模型：`Yolov8Ncnn.loadModel()`
- 原生实现：`Java_com_tencent_yolov8ncnn_Yolov8Ncnn_loadModel()`
- 模型路径定义：`yolov8ncnn.cpp:184-205`

### 相机管线
- NDK Camera2 API实现最高效率
- Surface生命周期通过`SurfaceHolder.Callback`管理
- 摄像头帧实时推理

### 性能配置
- **GPU加速**: 模型加载时设置`use_gpu=true`
- **CPU线程**: 通过`ncnn::set_omp_num_threads()`配置
- **Vulkan**: 可选通过`ncnn::Option().use_vulkan_compute`启用

## 开发任务

### 添加新模型
1. 将模型文件(.bin, .param)添加到`app/src/main/assets/`
2. 更新`yolov8ncnn.cpp:184-205`中的模型数组
3. 添加新模型ID常量和处理逻辑

### 自定义目标类别
- 修改类别名称：`yolo.cpp:370-372`
- 更新`generate_proposals()`中的检测逻辑
- 调整可视化颜色映射

### 设备兼容性
- **最低SDK**: 24 (Android 7.0)
- **相机要求**: 需要HAL3相机接口
- **架构支持**: arm64-v8a, armeabi-v7a, x86, x86_64

## 开发注意事项

### 环境依赖配置
- **OpenCV路径**: `app/src/main/jni/opencv-4.5.1-android-sdk/sdk/native/jni`
- **NCNN路径**: `app/src/main/jni/ncnn-20240410-android-vulkan/${ANDROID_ABI}/lib/cmake/ncnn`
- 需要在CMakeLists.txt中正确设置这两个依赖库的路径

### 已知限制
- 老旧设备可能缺少HAL3相机接口导致崩溃
- 小型模型在GPU上可能运行速度不如CPU
- 暗光环境下FPS可能因相机曝光时间增加而降低
- 所有模型都经过手动修改以支持动态输入形状

## 文件参考
- **构建配置**: `app/src/main/jni/CMakeLists.txt:5-9`
- **JNI入口**: `yolov8ncnn.cpp:113-114`
- **推理流程**: `yolo.cpp:300-310`
- **UI逻辑**: `MainActivity.java:54-122`
- **JNI桥接**: `Yolov8Ncnn.java:22-25`
