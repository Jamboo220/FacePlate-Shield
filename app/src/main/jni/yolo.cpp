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

#include "yolo.h"

#include <opencv2/core/core.hpp>
#include <opencv2/imgproc/imgproc.hpp>

#include "cpu.h"
#include "benchmark.h"

#include <android/log.h>

#include <omp.h> 


static float fast_exp(float x)
{
    union {
        uint32_t i;
        float f;
    } v{};
    v.i = (1 << 23) * (1.4426950409 * x + 126.93490512f);
    return v.f;
}

static float sigmoid(float x)
{
    return 1.0f / (1.0f + fast_exp(-x));
}
static float intersection_area(const Object& a, const Object& b)
{
    cv::Rect_<float> inter = a.rect & b.rect;
    return inter.area();
}

static void qsort_descent_inplace(std::vector<Object>& faceobjects, int left, int right)
{
    int i = left;
    int j = right;
    float p = faceobjects[(left + right) / 2].prob;

    while (i <= j)
    {
        while (faceobjects[i].prob > p)
            i++;

        while (faceobjects[j].prob < p)
            j--;

        if (i <= j)
        {
            // 交换
            std::swap(faceobjects[i], faceobjects[j]);

            i++;
            j--;
        }
    }
    {
        // 递归排序左边子数组
        {
            if (left < j) qsort_descent_inplace(faceobjects, left, j);
        }
        // 递归排序右边子数组
        {
            if (i < right) qsort_descent_inplace(faceobjects, i, right);
        }
    }
}

static void qsort_descent_inplace(std::vector<Object>& faceobjects)
{
    if (faceobjects.empty())
        return;

    qsort_descent_inplace(faceobjects, 0, faceobjects.size() - 1);
}

//NMS极大值抑制算法
static void nms_sorted_bboxes(const std::vector<Object>& faceobjects, std::vector<int>& picked, float nms_threshold)
{
    picked.clear(); // 清空上一次的结果

    const int n = faceobjects.size(); // 获取总的候选框的数量

    std::vector<float> areas(n);
    for (int i = 0; i < n; i++)
    {
        areas[i] = faceobjects[i].rect.width * faceobjects[i].rect.height;
    }

    for (int i = 0; i < n; i++)
    {
        const Object& a = faceobjects[i];

        int keep = 1;
        for (int j = 0; j < (int)picked.size(); j++)
        {
            const Object& b = faceobjects[picked[j]];

            // 交集面积
            float inter_area = intersection_area(a, b); 
            // 并集面积
            float union_area = areas[i] + areas[picked[j]] - inter_area;
            // float IoU = inter_area / union_area，交并比
            if (inter_area / union_area > nms_threshold)
                keep = 0;
        }

        if (keep)
            picked.push_back(i);
    }
}
static void generate_grids_and_stride(const int target_w, const int target_h, std::vector<int>& strides, std::vector<GridAndStride>& grid_strides)
{
    for (int i = 0; i < (int)strides.size(); i++)
    {
        int stride = strides[i];
        int num_grid_w = target_w / stride;
        int num_grid_h = target_h / stride;
        for (int g1 = 0; g1 < num_grid_h; g1++)
        {
            for (int g0 = 0; g0 < num_grid_w; g0++)
            {
                GridAndStride gs;
                gs.grid0 = g0;
                gs.grid1 = g1;
                gs.stride = stride;
                grid_strides.push_back(gs);
            }
        }
    }
}
//pred的大小由in_pad大小和stride决定，66列
static void generate_proposals(std::vector<GridAndStride> grid_strides, const ncnn::Mat& pred, float prob_threshold, std::vector<Object>& objects)
{
    const int num_points = grid_strides.size();   // 网格点的数量
    const int num_class = 2;
    const int reg_max_1 = 16;  //边界框回归参数数量

    for (int i = 0; i < num_points; i++)
    {
        const float* scores = pred.row(i) + 4 * reg_max_1; // 定位类别置信度数据的起始位置，前64个数据是四个边框概率分布的长度

        //寻找最高置信度的类别
        int label = -1;
        float score = -FLT_MAX;
        for (int k = 0; k < num_class; k++)
        {
            float confidence = scores[k];
            if (confidence > score)
            {
                label = k;
                score = confidence;
            }
        }
        float box_prob = sigmoid(score);  //将logit值转换为概率[0,1]
        if (box_prob >= prob_threshold)  //阈值过滤
        {   //对4*16的边界框概率矩阵按行进行归一化操作
            ncnn::Mat bbox_pred(reg_max_1, 4, (void*)pred.row(i)); //创建边界框预测矩阵，转换为4*16的矩阵
            {
                // 手动实现softmax
                for (int k = 0; k < 4; k++) // 遍历4行 (l, t, r, b)
                {
                    float* ptr = bbox_pred.row(k);

                    float max_val = -FLT_MAX;
                    for (int l = 0; l < reg_max_1; l++)
                    {
                        if (ptr[l] > max_val)
                        {
                            max_val = ptr[l];
                        }
                    }

                    float sum_exp = 0.f;
                    for (int l = 0; l < reg_max_1; l++)
                    {
                        ptr[l] = fast_exp(ptr[l] - max_val); // 使用快速指数函数
                        sum_exp += ptr[l];
                    }

                    float inv_sum = 1.f / sum_exp;
                    for (int l = 0; l < reg_max_1; l++)
                    {
                        ptr[l] *= inv_sum;
                    }
                }

                //  ncnn::Layer* softmax = ncnn::create_layer("Softmax");  // 临时创建softmax层

                //  ncnn::ParamDict pd;
                //  pd.set(0, 1); // 按行进行归一化
                //  pd.set(1, 1);
                //  softmax->load_param(pd);

                //  ncnn::Option opt;
                //  opt.num_threads = 1;        //设置单线程(数据量小的时候线程更快)
                //  opt.use_packing_layout = false; // 禁止数据打包优化

                //  softmax->create_pipeline(opt);

                //  softmax->forward_inplace(bbox_pred, opt);

                //  softmax->destroy_pipeline(opt);

                //  delete softmax;
            }

            float pred_ltrb[4];
            for (int k = 0; k < 4; k++)
            {
                float dis = 0.f;
                const float* dis_after_sm = bbox_pred.row(k);  // 定义一个行指针
                for (int l = 0; l < reg_max_1; l++)
                {
                    dis += l * dis_after_sm[l];  
                }

                pred_ltrb[k] = dis * grid_strides[i].stride;  //模型输入图中的某个检测单元的中心点到预测出的边界框的四个边的距离
            }
            
            //从特征图尺度映射回输入图像的尺寸
            float pb_cx = (grid_strides[i].grid0 + 0.5f) * grid_strides[i].stride;
            float pb_cy = (grid_strides[i].grid1 + 0.5f) * grid_strides[i].stride;

            float x0 = pb_cx - pred_ltrb[0];
            float y0 = pb_cy - pred_ltrb[1];
            float x1 = pb_cx + pred_ltrb[2];
            float y1 = pb_cy + pred_ltrb[3];

            Object obj;
            obj.rect.x = x0;
            obj.rect.y = y0;
            obj.rect.width = x1 - x0;
            obj.rect.height = y1 - y0;
            obj.label = label;
            obj.prob = box_prob;

            objects.push_back(obj);
        }
    }
}

Yolo::Yolo()
{
    // blob_pool_allocator: 管理网络中间特征图的内存池
    // 设置为0.f确保特征图内存精确匹配，避免浪费
    blob_pool_allocator.set_size_compare_ratio(0.f);
    
    // workspace_pool_allocator: 管理临时计算工作空间的内存池  
    // 设置为0.f确保工作空间内存精确匹配，提高效率
    workspace_pool_allocator.set_size_compare_ratio(0.f);
}


int Yolo::load(AAssetManager* mgr, const char* modeltype, int target_w,int target_h, const float* _mean_vals, const float* _norm_vals, bool use_gpu)
{
    // 加载新模型时，清空网络结构和内存池
    yolo.clear();  //清空之前加载的网络
    blob_pool_allocator.clear();    //清空Blob内存池
    workspace_pool_allocator.clear();   //  清空工作空间内存池

    ncnn::set_cpu_powersave(2); //设置CPU节能模式，0：禁用节能，使用所有CPU核心；1：中等节能，优先使用小核；2：最大性能模式，优先使用性能最强的大核心
    ncnn::set_omp_num_threads(ncnn::get_big_cpu_count()); // 限制OpenMP的线程数为该CPU中的大核

    yolo.opt = ncnn::Option();  // 创建一个新的选项对象

    // 启用后，即使加载的是FP32模型，NCNN也会在内存中将其转换为FP16进行存储和计算
    yolo.opt.use_fp16_packed = true;     // 启用fp16 packed内存布局，利于SIMD计算
    yolo.opt.use_fp16_storage = true;    // 将权重以fp16格式存储在内存中，内存占用减半
    yolo.opt.use_fp16_arithmetic = true; // 在计算时使用fp16指令，可能提速

#if NCNN_VULKAN
    yolo.opt.use_vulkan_compute = use_gpu;  //启用Vulkan GPU计算
#endif

    yolo.opt.num_threads = ncnn::get_big_cpu_count();    // 设置推理线程数是大核的个数，上述设置优先使用大核
    yolo.opt.blob_allocator = &blob_pool_allocator;      //设置Blob内存分配器
    yolo.opt.workspace_allocator = &workspace_pool_allocator;   //  设置工作空间分配器

    char parampath[256];    //param文件路径
    char modelpath[256];    //bin文件路径
    sprintf(parampath, "%s.param", modeltype); //param文本格式，描述网络结构、层类型、连接关系
    sprintf(modelpath, "%s.bin", modeltype);    // bin二进制格式，存储网络的权重参数

    yolo.load_param(mgr, parampath);    // 加载网络结构
    yolo.load_model(mgr, modelpath);    // 加载权重参数

    target_width = target_w;
    target_height = target_h;
    mean_vals[0] = _mean_vals[0];
    mean_vals[1] = _mean_vals[1];
    mean_vals[2] = _mean_vals[2];
    norm_vals[0] = _norm_vals[0];
    norm_vals[1] = _norm_vals[1];
    norm_vals[2] = _norm_vals[2];

    return 0;
}

int Yolo::detect(const cv::Mat& rgb, std::vector<Object>& objects)
{   //开始时间
    double time_begin = ncnn::get_current_time();

    int width = rgb.cols;
    int height = rgb.rows;

    float scale = std::min((float)target_width / width, (float)target_height / height);
    int scaled_w = width * scale;
    int scaled_h = height * scale;

    // 先用resize函数的INTER_NEAREST，然后再用ncnn::Mat::from_pixels()转换格式
//    cv::Mat resized_rgb;
//    cv::resize(rgb, resized_rgb, cv::Size(scaled_w, scaled_h), 0, 0, cv::INTER_NEAREST);
//    ncnn::Mat in = ncnn::Mat::from_pixels(resized_rgb.data, ncnn::Mat::PIXEL_RGB, scaled_w, scaled_h);

     // from_pixels_resize()默认采用双线性插值
     ncnn::Mat in = ncnn::Mat::from_pixels_resize(rgb.data, ncnn::Mat::PIXEL_RGB, width, height, scaled_w, scaled_h);

    int top_pad = (target_height - scaled_h) / 2;
    int bottom_pad = target_height - scaled_h - top_pad;
    int left_pad = (target_width - scaled_w) / 2;
    int right_pad = target_width - scaled_w - left_pad;

    ncnn::Mat in_pad;
    //对称填充
    ncnn::copy_make_border(in, in_pad, top_pad, bottom_pad, left_pad, right_pad, ncnn::BORDER_CONSTANT, 0.f); //常量填充方式，补0
    
    in_pad.substract_mean_normalize(0, norm_vals);//输入图像像素归一化
    // 预处理时间
    double time_preproc_done = ncnn::get_current_time();

    ncnn::Extractor ex = yolo.create_extractor(); //前向推理器

    ex.input("images", in_pad);  // 绑定前向推理器的输入

    ex.set_light_mode(true);

    std::vector<Object> proposals; // 创建Object结构体类型的候选框缓存区
    
    ncnn::Mat out;  
    ex.extract("output0", out);  // 绑定前向推力器的输出，执行推理，将结果存到out中
    __android_log_print(ANDROID_LOG_DEBUG, "YoloV8_Debug", "out matrix shape: w=%d, h=%d, c=%d", out.w, out.h, out.c);
    // 推理结束时间
    double time_infer_done = ncnn::get_current_time();

    std::vector<int> strides = {8, 16, 32}; // 推理步长
    std::vector<GridAndStride> grid_strides; // 用来保存生成的网格的位置和步长
    generate_grids_and_stride(in_pad.w,in_pad.h, strides, grid_strides);// 生成网格和步长
    generate_proposals(grid_strides, out, 0.4f, proposals);

    // 将 proposals 按照置信度从大到小排序
    qsort_descent_inplace(proposals);

    std::vector<int> picked;
    nms_sorted_bboxes(proposals, picked, 0.5f);   //根据NMS阈值，在候选框中选出低于lou（交并比）比低于NMS阈值的候选框

    int count = picked.size();

    objects.resize(count); //将objects的数量调整为最终检测框的数量
    for (int i = 0; i < count; i++)
    {
        objects[i] = proposals[picked[i]];

        //映射回原始图像
        float x0 = (objects[i].rect.x -left_pad) / scale;
        float y0 = (objects[i].rect.y - top_pad) / scale;
        float x1 = (objects[i].rect.x + objects[i].rect.width - left_pad) / scale;
        float y1 = (objects[i].rect.y + objects[i].rect.height - top_pad) / scale;

        //边界裁剪
        x0 = std::max(std::min(x0, (float)(width - 1)), 0.f);
        y0 = std::max(std::min(y0, (float)(height - 1)), 0.f);
        x1 = std::max(std::min(x1, (float)(width - 1)), 0.f);
        y1 = std::max(std::min(y1, (float)(height - 1)), 0.f);

        objects[i].rect.x = x0;
        objects[i].rect.y = y0;
        objects[i].rect.width = x1 - x0;
        objects[i].rect.height = y1 - y0;
    }

    // 根据面积来排序
    struct
    {
        bool operator()(const Object& a, const Object& b) const
        {
            return a.rect.area() > b.rect.area();
        }
    } objects_area_greater;
    std::sort(objects.begin(), objects.end(), objects_area_greater);
    //图像后处理时间
    double time_postproc_done = ncnn::get_current_time();

    __android_log_print(ANDROID_LOG_DEBUG, "NcnnPower", "Pre-process: %.2f ms", time_preproc_done - time_begin);
    __android_log_print(ANDROID_LOG_DEBUG, "NcnnPower", "Inference: %.2f ms", time_infer_done - time_preproc_done);
    __android_log_print(ANDROID_LOG_DEBUG, "NcnnPower", "Post-process: %.2f ms", time_postproc_done - time_infer_done);
    
    return 0;
}

int Yolo::draw(cv::Mat& rgb, const std::vector<Object>& objects)
{
    // 在函数开始时记录时间戳
    double time_draw_begin = ncnn::get_current_time();

    static const char* class_names[] = {
            "Carplate","Personface"
    };

    static const unsigned char colors[19][3] = {
        { 54,  67, 244},
        { 99,  30, 233},
        {176,  39, 156},
        {183,  58, 103},
        {181,  81,  63},
        {243, 150,  33},
        {244, 169,   3},
        {212, 188,   0},
        {136, 150,   0},
        { 80, 175,  76},
        { 74, 195, 139},
        { 57, 220, 205},
        { 59, 235, 255},
        {  7, 193, 255},
        {  0, 152, 255},
        { 34,  87, 255},
        { 72,  85, 121},
        {158, 158, 158},
        {139, 125,  96}
    };

    int color_index = 0;

    for (size_t i = 0; i < objects.size(); i++)
    {
        const Object& obj = objects[i];

        // 最近邻插值模糊
        cv::Rect roi = obj.rect;
        roi.x = std::max(0, roi.x);
        roi.y = std::max(0, roi.y);
        roi.width = std::min(roi.width, rgb.cols - roi.x);
        roi.height = std::min(roi.height, rgb.rows - roi.y);

        if (roi.width > 0 && roi.height > 0)
        {
            cv::Mat roi_mat = rgb(roi);

            int w = roi_mat.cols;
            int h = roi_mat.rows;

            cv::Mat temp;
            int new_w = std::max(1, w / 32);
            int new_h = std::max(1, h / 32);
            cv::resize(roi_mat, temp, cv::Size(new_w, new_h), 0, 0, cv::INTER_NEAREST); //最近邻插值

            cv::resize(temp, roi_mat, roi.size(), 0, 0, cv::INTER_NEAREST);
        }

//         // 高斯模糊处理
//         cv::Rect roi = obj.rect;
//         // 确保ROI在图像边界内
//         roi.x = std::max(0, roi.x);
//         roi.y = std::max(0, roi.y);
//         roi.width = std::min(roi.width, rgb.cols - roi.x);
//         roi.height = std::min(roi.height, rgb.rows - roi.y);
//
//         if (roi.width > 0 && roi.height > 0)
//         {
//             cv::Mat roi_mat = rgb(roi);
//
//             // 计算高斯核的大小，必须是奇数。可以根据ROI大小动态调整模糊程度。
//             // 这里我们取ROI尺寸的1/5作为核的大小，并确保它是奇数。
//             int ksize_w = (roi.width / 5) | 1;
//             int ksize_h = (roi.height / 5) | 1;
//
//             // 应用高斯模糊
//             cv::GaussianBlur(roi_mat, roi_mat, cv::Size(ksize_w, ksize_h), 0, 0);
//         }
        
//         // 均值模糊处理
//         cv::Rect roi = obj.rect;
//         // 确保ROI在图像边界内
//         roi.x = std::max(0, roi.x);
//         roi.y = std::max(0, roi.y);
//         roi.width = std::min(roi.width, rgb.cols - roi.x);
//         roi.height = std::min(roi.height, rgb.rows - roi.y);
//
//         if (roi.width > 0 && roi.height > 0)
//         {
//             cv::Mat roi_mat = rgb(roi);
//
//             // 计算模糊核的大小。可以根据ROI大小动态调整模糊程度。
//             // 这里我们取ROI尺寸的1/5作为核的大小。
//             int ksize_w = std::max(1, roi.width / 5);
//             int ksize_h = std::max(1, roi.height / 5);
//
//             // 应用均值模糊
//             cv::blur(roi_mat, roi_mat, cv::Size(ksize_w, ksize_h));
//         }
        
        const unsigned char* color = colors[color_index % 19];
        color_index++;

        cv::Scalar cc(color[0], color[1], color[2]);

        // 绘制检测框边框（可选，为了标记检测区域）
        cv::rectangle(rgb, obj.rect, cc, 4);

        char text[256];
        sprintf(text, "%s %.1f%%", class_names[obj.label], obj.prob * 100);

        int baseLine = 0;
        cv::Size label_size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 1, 1, &baseLine);

        int x = obj.rect.x;
        int y = obj.rect.y - label_size.height - baseLine;
        if (y < 0)
            y = 0;
        if (x + label_size.width > rgb.cols)
            x = rgb.cols - label_size.width;

        cv::rectangle(rgb, cv::Rect(cv::Point(x, y), cv::Size(label_size.width, label_size.height + baseLine)), cc, -1);

        cv::Scalar textcc = (color[0] + color[1] + color[2] >= 381) ? cv::Scalar(0, 0, 0) : cv::Scalar(255, 255, 255);

        cv::putText(rgb, text, cv::Point(x, y + label_size.height), cv::FONT_HERSHEY_SIMPLEX, 1, textcc, 1);
   }

    // 在函数末尾，返回之前，记录结束时间戳并打印耗时
    double time_draw_end = ncnn::get_current_time();
    __android_log_print(ANDROID_LOG_DEBUG, "NcnnPower", "Drawing: %.2f ms", time_draw_end - time_draw_begin);

    return 0;
}
