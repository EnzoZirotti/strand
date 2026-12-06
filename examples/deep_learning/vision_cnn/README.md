# Native Computer Vision & 2D CNN (`vision_cnn`)

Demonstrates Strand's pure-C11 image processing library (`img.*`) and 2D Convolutional Neural Network (`neural.conv2d`, `neural.maxpool2d`, `neural.flatten`, `neural.linear`) trained end-to-end with reverse-mode automatic differentiation.

## What It Demonstrates

1. **Native Image Processing & Pure-C11 PNG Codec** — Procedural drawing (`fill_rect`, `draw_circle`), lossless PNG encode + decode round-trip, bilinear `resize`, `crop`, `rotate90`, `flip_h`, `grayscale`, `blur`, `sharpen`, Sobel `edges`, `threshold`, arbitrary 2D `convolve`, luminance `histogram`, and direct conversion to `array` and NCHW `tensor` (`to_array` / `to_tensor` / `to_gray_tensor`).
2. **End-to-End 2D CNN** — Trains `Conv2D(1→6, k=3) → ReLU → MaxPool2D(2) → Conv2D(6→12, k=3) → ReLU → MaxPool2D(2) → Flatten → Linear(192→3)` with `neural.adam` on 16×16 images across 3 visual classes (Circle, Square, Horizontal Bar) and evaluates on shifted test images.

## Run

```bash
strandc examples/deep_learning/vision_cnn/main.strand -o vision_cnn
./vision_cnn
```
