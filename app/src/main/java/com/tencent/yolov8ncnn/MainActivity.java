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

//声明类所在的包
package com.tencent.yolov8ncnn;

import android.Manifest;
import android.app.Activity;
import android.content.ContentValues;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.PixelFormat;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.AdapterView;
import android.widget.Button;
import android.widget.Spinner;
import android.widget.ArrayAdapter;
import android.widget.Toast;

import androidx.core.app.ActivityCompat;
import androidx.core.content.ContextCompat;

// 继承 Android 框架里的 Activity 类，用来监听 SurfaceView 的生命周期（创建/变化/销毁）。
public class MainActivity extends Activity implements SurfaceHolder.Callback
{
    //申请相机权限的请求码，常量
    public static final int REQUEST_CAMERA = 100;
    public static final int REQUEST_STORAGE = 101;

    //自定义类Yolov8Ncnn,并初始化创建一个实例
    private Yolov8Ncnn yolov8ncnn = new Yolov8Ncnn();

    private Button buttonToggleInference;
    private boolean isInferenceEnabled = false;
    private int facing = 0;   // 0/1，表示前置/后置

    private Spinner spinnerModel;
    private Spinner spinnerCPUGPU;
    private Spinner spinnerResolution;
    private int current_model = 0;
    private int current_cpugpu = 0;
    private int current_resolution = 1; // 默认1080P
    
    private Button buttonSettings;
    private Button buttonCapturePhoto;

    // 相机预览+检测结果的画布
    private SurfaceView cameraView;

    @Override
    public void onCreate(Bundle savedInstanceState)
    {
        super.onCreate(savedInstanceState); 
        setContentView(R.layout.main);  //加载布局文件

        //避免Activity屏幕在预览/推理时自动熄屏
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        //找到layout文件中的SurfaceView控件中id为cameraview
        cameraView = (SurfaceView) findViewById(R.id.cameraview);

        cameraView.getHolder().setFormat(PixelFormat.RGBA_8888);
        cameraView.getHolder().addCallback(this);

        Button buttonSwitchCamera = (Button) findViewById(R.id.buttonSwitchCamera);
        buttonSwitchCamera.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View arg0) {

                int new_facing = 1 - facing;

                yolov8ncnn.closeCamera();

                yolov8ncnn.openCamera(new_facing);

                facing = new_facing;
            }
        });

        spinnerModel = (Spinner) findViewById(R.id.spinnerModel);
        ArrayAdapter<CharSequence> adapterModel = ArrayAdapter.createFromResource(this,
                R.array.model_array, R.layout.spinner_item_centered);
        adapterModel.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinnerModel.setAdapter(adapterModel);
        //给这个 Spinner 设置一个选中事件监听器。OnItemSelectedListener 有两个回调：onItemSelected 和 onNothingSelected。
        spinnerModel.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> arg0, View arg1, int position, long id)
            {
                if (position != current_model)
                {
                    current_model = position;
                    reload();
                }
            }

            @Override
            public void onNothingSelected(AdapterView<?> arg0)
            {
            }
        });

        spinnerCPUGPU = (Spinner) findViewById(R.id.spinnerCPUGPU);
        ArrayAdapter<CharSequence> adapterCPUGPU = ArrayAdapter.createFromResource(this,
                R.array.cpugpu_array, R.layout.spinner_item_centered);
        adapterCPUGPU.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinnerCPUGPU.setAdapter(adapterCPUGPU);
        spinnerCPUGPU.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> arg0, View arg1, int position, long id)
            {
                if (position != current_cpugpu)
                {
                    current_cpugpu = position;
                    reload();
                }
            }

            @Override
            public void onNothingSelected(AdapterView<?> arg0)
            {
            }
        });

        // 分辨率选择器初始化
        spinnerResolution = (Spinner) findViewById(R.id.spinnerResolution);
        ArrayAdapter<CharSequence> adapterResolution = ArrayAdapter.createFromResource(this,
                R.array.resolution_array, R.layout.spinner_item_centered);
        adapterResolution.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinnerResolution.setAdapter(adapterResolution);
        spinnerResolution.setSelection(current_resolution); // 设置默认选中1080P
        spinnerResolution.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> arg0, View arg1, int position, long id)
            {
                if (position != current_resolution)
                {
                    current_resolution = position;
                    // 设置新的相机分辨率
                    yolov8ncnn.setCameraResolution(current_resolution);
                    // 重新打开相机以应用新分辨率
                    yolov8ncnn.closeCamera();
                    yolov8ncnn.openCamera(facing);
                }
            }

            @Override
            public void onNothingSelected(AdapterView<?> arg0)
            {
            }
        });

        // 推理开关按钮事件处理
        buttonToggleInference = (Button) findViewById(R.id.buttonToggleInference);
        buttonToggleInference.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                // 切换推理状态
                isInferenceEnabled = !isInferenceEnabled;

                // 调用JNI接口设置原生层的推理开关
                yolov8ncnn.setInferenceEnabled(isInferenceEnabled);

                // 更新按钮文字
                if (isInferenceEnabled) {
                    buttonToggleInference.setText(R.string.toggle_inference_on);
                } else {
                    buttonToggleInference.setText(R.string.toggle_inference_off);
                }

                Log.d("MainActivity", "推理状态切换为: " + (isInferenceEnabled ? "开启" : "关闭"));
            }
        });
        // 设置推理初始状态
        yolov8ncnn.setInferenceEnabled(isInferenceEnabled);

        // 拍照按钮事件处理
        buttonCapturePhoto = (Button) findViewById(R.id.buttonCapturePhoto);
        buttonCapturePhoto.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                capturePhoto();
            }
        });

        reload();
    }

    private void reload()
    {
        boolean ret_init = yolov8ncnn.loadModel(getAssets(), current_model, current_cpugpu);
        if (!ret_init)
        {
            Log.e("MainActivity", "yolov8ncnn loadModel failed");
        }
    }


    //当SurfaceView的绘图表面被系统成功创建的时候调用该方法
    @Override
    public void surfaceCreated(SurfaceHolder holder)
    {
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height)
    {
        yolov8ncnn.setOutputWindow(holder.getSurface());
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder)
    {
    }

    //可见可交互
    @Override
    public void onResume()
    {
        super.onResume();
        //没有相机权限，就向系统发起权限申请
        if (ContextCompat.checkSelfPermission(getApplicationContext(), Manifest.permission.CAMERA) == PackageManager.PERMISSION_DENIED)
        {
            ActivityCompat.requestPermissions(this, new String[] {Manifest.permission.CAMERA}, REQUEST_CAMERA);
        }

        yolov8ncnn.openCamera(facing);
    }
    //可见不可交互
    @Override
    public void onPause()
    {
        super.onPause();

        yolov8ncnn.closeCamera();

    }

    // 拍照功能
    private void capturePhoto()
    {
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.WRITE_EXTERNAL_STORAGE) 
                != PackageManager.PERMISSION_GRANTED) {
            ActivityCompat.requestPermissions(this, 
                    new String[]{Manifest.permission.WRITE_EXTERNAL_STORAGE}, REQUEST_STORAGE);
            return;
        }

        // 调用原生方法进行拍照和推理
        Bitmap capturedBitmap = yolov8ncnn.capturePhoto();
        if (capturedBitmap != null) {
            saveImageToGallery(capturedBitmap);
            Toast.makeText(this, R.string.photo_captured, Toast.LENGTH_SHORT).show();
        } else {
            Toast.makeText(this, R.string.photo_capture_failed, Toast.LENGTH_SHORT).show();
        }
    }

    // 保存图片到相册
    private void saveImageToGallery(Bitmap bitmap)
    {
        ContentValues values = new ContentValues();
        values.put(MediaStore.Images.Media.DISPLAY_NAME, "detection_" + System.currentTimeMillis() + ".jpg");
        values.put(MediaStore.Images.Media.MIME_TYPE, "image/jpeg");
        values.put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES);

        Uri uri = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
        if (uri != null) {
            try {
                bitmap.compress(Bitmap.CompressFormat.JPEG, 90, getContentResolver().openOutputStream(uri));
            } catch (Exception e) {
                Log.e("MainActivity", "保存图片失败: " + e.getMessage());
            }
        }
    }

    // 权限请求回调
    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults)
    {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQUEST_STORAGE) {
            if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                capturePhoto();
            } else {
                Toast.makeText(this, "需要存储权限才能保存照片", Toast.LENGTH_SHORT).show();
            }
        }
    }
}
