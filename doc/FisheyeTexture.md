# 贴图预览（网格 + 鱼眼/针孔图像 + 位姿）

`QT_LYJ` 的贴图预览支持两类数据集：

- **鱼眼双目**：PLY 网格 + `Tcws/tcw_*.txt` + `Tlr.txt` + 鱼眼相机；
- **原来的单目针孔**：PLY 网格 + `cam_*.txt` + `rt_*.txt` + 普通针孔相机。

在 OpenGL 中把每帧图像投影到网格上显示，支持逐帧切换与悬停查看原图。

## 数据目录约定

```
dataset/
  images/
    cam0/frame_0001.jpg ...
    cam1/frame_0001.jpg ...
  cams/
    cam_0.txt
    cam_1.txt
  Tcws/
    tcw_0.txt ...
  Tlr.txt
  frames.txt            # 可选；有则按其中映射，否则按文件顺序配对
  sparse/
    0/images.bin        # 可选；存在时用于估计网格与位姿的坐标系关系
```

### 单目针孔数据集（兼容原流程）

目录结构：

```
dataset/
  0.jpg 1.jpg ...              # 按帧号命名的图像
  cam_0.txt cam_1.txt ...      # 每帧相机：
                               #   fx = ...
                               #   fy = ...
                               #   cx = ...
                               #   cy = ...
  rt_0.txt rt_1.txt ...        # 每帧位姿，三行 3x4（行主序）或 4x4
  mesh.ply                     # 网格（毫米）
```

程序会自动识别：根目录同时有 `cam_*.txt` 和 `rt_*.txt`、且没有 `Tcws/tcw_*.txt` 时，按单目针孔加载。

- `rt_*.txt` 约定 `p_cam = R * p_world + t`；
- 原流程中网格和位姿平移都是**毫米**，默认都乘 `0.001` 转米；如果数据已经是米，在对话框取消“单目 rt_*.txt 为毫米单位”；
- 只有一路相机，预览窗口会隐藏“右目”，帧标签显示“单目”；
- 不需要 `Tlr.txt`，也不需要 COLMAP 稀疏模型。

## 相机参数 `cams/cam_X.txt`

```
fx fy
cx cy
k1 k2 k3 k4
```

第二行是 **主点 cx、cy**（与 COLMAP `OPENCV_FISHEYE` 参数一致），不是图像宽高；图像宽高由实际图像自动读取。

也兼容：

- 单行 8 个数：`fx fy cx cy k1 k2 k3 k4`
- 单行 4 个数：针孔 `fx fy cx cy`
- `key = value` 形式（`fx = ...`、`cx = ...`、`k1 = ...`，可选 `width/height`）

### 位姿 `Tcws/tcw_i.txt`

```
R00 R01 R02
R10 R11 R12
R20 R21 R22
t0
t1
t2
```

即 `p_cam = R * p_world + t`（`Tcw`）。也兼容三行 3x4 的行主序写法。

右目位姿由 `Tlr.txt` 推出：`T_right = inverse(Tlr) * T_left`（文件约定 `p_left = Tlr * p_right`）。

### 网格

- 支持三角面与四边面 PLY（四边面自动拆成两个三角形）；
- 如果没有面片（点云 PLY），默认自动尝试同目录的 `*_mesh.ply`，例如
  `points3D_colmap_normals.ply` → `points3D_colmap_mesh.ply`；
- 也可以勾选对话框里的“无面片时按点云贴图”：每个 3D 点的位置固定，切换帧只更新颜色，
  不会出现表面纹理滑动（适合检查位姿/颜色，但点云比较稀疏）。

## 界面使用

主界面 → **鱼眼贴图预览**：

1. 选择数据集目录（鱼眼用 `images/ + cams/ + Tcws/ + Tlr.txt`；单目用根目录的 `*.jpg + cam_*.txt + rt_*.txt`）；
2. 选择 PLY 网格；
3. 位姿来源（仅鱼眼双目有效）：
   - `Tcws + Tlr（自动对齐）`：用 `Tcws/Tlr` 做投影；若存在 COLMAP 稀疏模型，会自动估计刚体变换并把网格对齐到 `Tcws` 坐标系；
   - `Tcws + Tlr（网格已对齐）`：不做变换；
   - `COLMAP 稀疏位姿`：直接使用 `sparse/0/images.bin` 中的位姿；
4. 设置帧范围与纹理分辨率后开始预览。

预览窗口：

- `←/→` 切换帧，`W/A/S/D` 上/左/下/右移动，`Q/E` 缩小/放大，`B` 切换左右目；
- `T` 贴图、`F` 网格、`V` 点云、`R` 重置视角；
- 鼠标左键旋转，Ctrl+左键、中键或右键拖动平移，Shift+左键拖动缩放，滚轮缩放，双击重设旋转中心；
- `相机视角` 按钮可把视图切换到当前帧相机朝向，`重置视角` 回到网格包围盒视角；
- 悬停网格时右侧显示该面片对应的鱼眼原图区域。

## 命令行

```bat
QT_LYJBin.exe --fisheye-demo <dataset> <mesh.ply> [--pose tcws|tcws-raw|colmap] [--frame N] [--side 0|1] [--screenshot out.png]
```

- `--pose tcws`：Tcws + Tlr，并自动对齐网格（默认）；
- `--pose tcws-raw`：Tcws + Tlr，不做网格变换；
- `--pose colmap`：使用 COLMAP 稀疏位姿；
- `--screenshot`：启动后截图并退出，便于自动化验证。

示例：

```bat
QT_LYJBin.exe --fisheye-demo D:\data\snfisheye D:\SLAM_LYJ_Packages\FastSFM\tmp\points3D_colmap_normals.ply ^
  --pose tcws --frame 0 --side 0 --screenshot tmp\preview.png
```

## 坐标系统说明

`Tcws` 与网格可能不在同一世界坐标系：

- `Tcws` 是 FastSFM 优化后的全局位姿；
- COLMAP 稀疏模型通常以第一张注册图像为世界原点；
- 程序会读取 `sparse/0/images.bin`，用公共帧估计 `Tcws = COLMAP * G`，再把网格乘 `G^-1` 对齐到 `Tcws` 坐标系；
- 若估计出的 `G` 接近单位阵，状态栏会显示“网格与位姿坐标系一致”。

## 性能与已知限制

- 图像按帧懒加载，纹理缓存最近 10 帧；默认纹理边长 1024，可在对话框中调整到 2048；
- 贴图坐标按**片元**计算（顶点着色器只传递相机坐标），鱼眼边缘畸变强时也不会因屏幕空间插值产生纹理漂移；
- **逐帧遮挡**：加载某帧时，会从该帧相机视角把网格渲染成一张线性深度图；片元着色器比较“当前片元在该相机下的深度”和“最近表面深度”，如果片元被前景挡住则丢弃，避免前景纹理穿透到背景；
- 深度图随纹理一起按 LRU 缓存（最近 10 帧），切换回已加载帧不会重复计算；
- 左右目由 `Tlr` 关联；单目数据集只有一路图像，窗口会隐藏“右目”；
- 网格若只有平面结构（例如仅由稀疏点重建出的天花板/地面），预览会呈平面贴图效果，这是数据本身的几何决定的。
