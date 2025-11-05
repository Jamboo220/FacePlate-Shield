@echo off
"C:\\Users\\jamboo\\AppData\\Local\\Android\\Sdk\\cmake\\3.31.0\\bin\\cmake.exe" ^
  "-HC:\\Users\\jamboo\\Desktop\\android_yolov8_ncnn\\ncnn-android-yolov8-main\\FacePlate Shield\\app\\src\\main\\jni" ^
  "-DCMAKE_SYSTEM_NAME=Android" ^
  "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON" ^
  "-DCMAKE_SYSTEM_VERSION=24" ^
  "-DANDROID_PLATFORM=android-24" ^
  "-DANDROID_ABI=arm64-v8a" ^
  "-DCMAKE_ANDROID_ARCH_ABI=arm64-v8a" ^
  "-DANDROID_NDK=C:\\Users\\jamboo\\AppData\\Local\\Android\\Sdk\\ndk\\23.1.7779620" ^
  "-DCMAKE_ANDROID_NDK=C:\\Users\\jamboo\\AppData\\Local\\Android\\Sdk\\ndk\\23.1.7779620" ^
  "-DCMAKE_TOOLCHAIN_FILE=C:\\Users\\jamboo\\AppData\\Local\\Android\\Sdk\\ndk\\23.1.7779620\\build\\cmake\\android.toolchain.cmake" ^
  "-DCMAKE_MAKE_PROGRAM=C:\\Users\\jamboo\\AppData\\Local\\Android\\Sdk\\cmake\\3.31.0\\bin\\ninja.exe" ^
  "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=C:\\Users\\jamboo\\Desktop\\android_yolov8_ncnn\\ncnn-android-yolov8-main\\FacePlate Shield\\app\\build\\intermediates\\cxx\\Debug\\1mo6p265\\obj\\arm64-v8a" ^
  "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=C:\\Users\\jamboo\\Desktop\\android_yolov8_ncnn\\ncnn-android-yolov8-main\\FacePlate Shield\\app\\build\\intermediates\\cxx\\Debug\\1mo6p265\\obj\\arm64-v8a" ^
  "-DCMAKE_BUILD_TYPE=Debug" ^
  "-BC:\\Users\\jamboo\\Desktop\\android_yolov8_ncnn\\ncnn-android-yolov8-main\\FacePlate Shield\\app\\.cxx\\Debug\\1mo6p265\\arm64-v8a" ^
  -GNinja
