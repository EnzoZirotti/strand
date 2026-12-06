# Deep Learning & Autograd Workbench (`neural_workbench`)

A self-contained native deep learning suite in Strand compiled AOT to native machine code (with automatic NVIDIA CUDA GEMM offload when `neural.use_gpu(True)` is enabled and a CUDA GPU is present).

## What It Demonstrates

1. **Autograd & Finite-Difference Gradient Check** — Verifies exact reverse-mode automatic differentiation through `matmul`, broadcasting `+`, `gelu`, `pow`, and `mean`.
2. **3-Layer MLP (`neural.sequential`)** — Classifies non-linear 2D concentric rings using `Linear -> GELU -> Linear -> ReLU -> Linear` trained with `neural.adam` and `neural.cross_entropy`, including lossless `.snn` weight `save()` / `load_weights()` round-trip verification.
3. **Elman RNN with Full BPTT** — Trains `neural.rnn_last` with gradient clipping (`opt.clip_grad`) to classify temporal trend sequences.
4. **Mini-Transformer Encoder Block** — Composes `neural.embedding`, `neural.layernorm`, 4-head `neural.attention`, residual skip connections (`x + attn.forward(...)`), mean pooling, and a classification head trained end-to-end.
5. **CUDA GPU GEMM Offload** — Enables `neural.use_gpu(True)` to dispatch tiled 16×16 shared-memory double-precision CUDA GEMM kernels with seamless CPU fallback.

## Run

```bash
strandc examples/deep_learning/neural_workbench/main.strand -o neural_workbench
./neural_workbench
```
