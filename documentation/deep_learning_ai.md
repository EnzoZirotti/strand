# Deep Learning, NLP & Computer Vision in Strand (`nn`, `nlp`, `img`)

Strand includes a **native deep learning & AI stack** compiled ahead of time to native C11 machine code — with **optional NVIDIA CUDA GPU GEMM offload** (`neural.use_gpu(True)`), pure-C11 **NLP & vector similarity search** (`nlp.*`), and pure-C11 **image processing + PNG/BMP/PPM codecs** (`img.*`).

---

## 1. Autograd Tensors & Dynamic Computational Graph (`nn`, `tensor`)

Every `tensor` stores up to 4D data (`(N, C, H, W)` or `(B, T, D)` or `(M, N)`), its gradient buffer, and dynamic parent edges for reverse-mode automatic differentiation.

### Constructors & Device Control

| Function | Signature | Description |
|---|---|---|
| `neural.tensor(spec[, req_grad])` | `(text[, bool]) -> tensor` | Parses 1D/2D tensor literal (e.g. `"1, 2; 3, 4"`). Default `req_grad = false`. |
| `neural.from_array(arr[, req_grad])` | `(array[, bool]) -> tensor` | Converts any 1D–4D `array` into a `tensor`. |
| `neural.zeros(shape[, req_grad])` | `(text[, bool]) -> tensor` | Zero-filled tensor with shape spec (e.g. `"16,1,28,28"`). |
| `neural.ones(shape[, req_grad])` | `(text[, bool]) -> tensor` | One-filled tensor. |
| `neural.randn(shape[, scale, req_grad])` | `(text[, float, bool]) -> tensor` | Standard normal random tensor scaled by `scale` (default `1.0`). |
| `neural.rand(shape[, req_grad])` | `(text[, bool]) -> tensor` | Uniform \([0, 1)\) random tensor. |
| `neural.seed(seed)` | `(int) -> void` | Sets deterministic RNG seed for weight initialization & dropout. |
| `neural.use_gpu(enable)` | `(bool) -> bool` | Enables/disables tiled 16×16 shared-memory CUDA GEMM offload when an NVIDIA GPU is present. |
| `neural.gpu_available()` | `() -> bool` | Returns `true` if a CUDA-capable GPU is linked and detected. |
| `neural.device()` | `() -> text` | Active compute device string (e.g. `"cuda(10496 cores)"` or `"cpu"`). |
| `neural.set_grad(enabled)` | `(bool) -> void` | Toggles autograd graph recording (disable during inference/evaluation). |
| `neural.clear_graph()` | `() -> void` | Frees all intermediate autograd graph tensors while preserving layer parameters and leaf tensors. |

### Differentiable Tensor Operations & Activations

- **Operators** (full broadcasting & exact backward reduction): `a + b`, `a - b`, `a * b`, `a / b`, `-a`, scalar arithmetic `a + s`, `s - a`, `a * s`, `a / s`, `s / a`.
- **Linear Algebra & Shape**: `a.matmul(b)` (2D `(M,K)@(K,N)`, 3D×2D `(B,T,K)@(K,N)`, batched 3D `(B,M,K)@(B,K,N)`), `a.transpose()`, `a.reshape(shape)`.
- **Reductions**: `a.sum()`, `a.mean()`, `a.sum_axis(axis)`, `a.mean_axis(axis)`.
- **Elementwise Math**: `a.pow(p)`, `a.exp()`, `a.log()`, `a.sqrt()`, `a.abs()`.
- **Activations**: `a.relu()`, `a.leaky_relu([alpha])`, `a.sigmoid()`, `a.tanh()`, `a.gelu()`, `a.silu()`, `a.softmax()`, `a.log_softmax()`.
- **Indexing & Inspection**: `a[i]`, `a[r, c]`, `a[i] = v`, `a[r, c] = v`, `a.item()`, `a.grad() -> array`, `a.to_array() -> array`, `a.detach() -> tensor`, `a.shape()`, `a.ndim()`, `a.size()`, `a.len()`, `a.zero_grad()`, `loss.backward()`, `a.free()`.

### Loss Functions

| Function | Description |
|---|---|
| `neural.mse_loss(pred, target)` | Mean Squared Error loss. |
| `neural.mae_loss(pred, target)` | Mean Absolute Error (L1) loss. |
| `neural.bce_loss(probs, target)` | Binary Cross-Entropy loss (clamped for stability). |
| `neural.cross_entropy(logits, targets)` | Numerically stable softmax cross-entropy accepting 1D class indices `(N,)` or 2D one-hot `(N, C)`. |

---

## 2. Neural Network Layers, Sequential & Optimizers (`layer`, `optimizer`)

### Layer Constructors

| Constructor | Input → Output Shape | Description |
|---|---|---|
| `neural.linear(in_f, out_f)` | `(..., in_f) → (..., out_f)` | Dense affine layer (Xavier init); works on 2D and 3D tensors. |
| `neural.conv2d(in_ch, out_ch, k[, stride, pad])` | `(N, C_in, H, W) → (N, C_out, H_o, W_o)` | 2D convolution via im2col + GEMM with exact analytical `dX`/`dW`/`db`. |
| `neural.maxpool2d(k[, stride])` | `(N, C, H, W) → (N, C, H_o, W_o)` | 2D max pooling with argmax backward routing. |
| `neural.flatten()` | `(N, d1, ...) → (N, d1*...)` | Flattens spatial/channel dimensions for fully connected heads. |
| `neural.rnn(in_sz, hid_sz)` | `(B, T, D) → (B, T, H)` | Elman RNN returning all hidden states with full Backpropagation Through Time (BPTT). |
| `neural.rnn_last(in_sz, hid_sz)` | `(B, T, D) → (B, H)` | Elman RNN returning final step hidden state with full BPTT. |
| `neural.attention(d_model[, n_heads])` | `(B, T, D) → (B, T, D)` | Multi-Head Scaled Dot-Product Self-Attention (`Q/K/V/O` projections + softmax attention backward). |
| `neural.layernorm(features)` | `(..., D) → (..., D)` | Learnable `gamma`/`beta` Layer Normalization over the last dimension. |
| `neural.embedding(vocab_size, embed_dim)` | `(B, T) → (B, T, D)` | Learnable token embedding lookup table with sparse scatter-add gradients. |
| `neural.dropout([p])` | same shape | Inverted dropout (active when `layer.train(True)`, identity when `layer.train(False)`). |
| `neural.relu()`, `neural.gelu()`, `neural.tanh()`, `neural.sigmoid()` | same shape | Activation layers for `neural.sequential()`. |
| `neural.sequential()` | chained | Sequential layer container (`seq.add(layer)`). |

### Layer Methods

- `l.forward(x) -> tensor`
- `seq.add(child_layer)`
- `l.train(bool)` (propagates recursively through `Sequential`)
- `l.weight() -> tensor`, `l.bias() -> tensor`
- `l.param_count() -> int`, `l.summary() -> text`
- `l.save(path) -> bool`, `l.load_weights(path) -> bool` (lossless binary `.snn` parameter persistence)
- `l.free()`

### Optimizers (`optimizer`)

| Constructor / Method | Signature | Description |
|---|---|---|
| `neural.sgd([lr, momentum, weight_decay])` | `(float, float, float) -> optimizer` | SGD with optional momentum and L2 weight decay. Defaults: `0.01, 0.0, 0.0`. |
| `neural.adam([lr, beta1, beta2, weight_decay])` | `(float, float, float, float) -> optimizer` | Bias-corrected Adam optimizer. Defaults: `0.001, 0.9, 0.999, 0.0`. |
| `opt.add(layer_or_tensor)` | `(layer \| tensor) -> void` | Registers all parameters of a layer / `Sequential` or a standalone leaf `tensor`. |
| `opt.zero_grad()` | `() -> void` | Zeroes gradients on all registered parameters. |
| `opt.clip_grad(max_norm)` | `(float) -> void` | Global L2 gradient-norm clipping for RNN / Transformer training stability. |
| `opt.set_lr(lr)` | `(float) -> void` | Updates learning rate dynamically (LR scheduling). |
| `opt.step()` | `() -> void` | Applies one optimization update step. |

### Minimal Training Loop Pattern

```strand
for epoch in range(100):
  opt.zero_grad()
  logits = net.forward(X)
  loss = neural.cross_entropy(logits, y)
  loss.backward()
  opt.clip_grad(1.0)
  opt.step()
  neural.clear_graph()   // frees all intermediate graph tensors cleanly
end
```

---

## 3. Native NLP, TF-IDF, BM25 & Vector Similarity Search (`nlp`, `vocab`, `vecindex`)

| Function / Method | Signature | Description |
|---|---|---|
| `nlp.tokenize(text)` | `(text) -> list` | Lowercased word tokenizer. |
| `nlp.ngrams(tokens_list, n)` | `(list, int) -> list` | Builds contiguous `n`-grams from a token list. |
| `nlp.word_freq(text)` | `(text) -> map` | Token frequency counts. |
| `nlp.cosine_sim(a, b)` / `dot_sim` / `l2_dist` | `(array, array) -> float` | Vector similarity and distance metrics. |
| `nlp.bm25_search(docs_list, query[, top_k])` | `(list, text[, int]) -> table` | Okapi BM25 ranked search returning `rank,doc_id,score,text`. |
| `nlp.vocab()` | `() -> vocab` | Creates a vocabulary + TF-IDF + embedding processor. |
| `voc.fit(docs_list[, max_vocab])` | `(list[, int]) -> void` | Fits token IDs (`<pad>=0, <unk>=1, <bos>=2, <eos>=3`) and smooth IDF weights. |
| `voc.size()` | `() -> int` | Total vocabulary size. |
| `voc.encode(text)` / `voc.decode(ids)` | `array` / `text` | Converts text ↔ 1D token ID `array`. |
| `voc.tfidf(docs_list)` / `voc.tfidf_query(text)` | `array` | L2-normalized sublinear TF-IDF matrix `(N, V)` or query vector `(V,)`. |
| `voc.embed(text[, dim])` | `(text[, int]) -> array` | L2-normalized IDF-weighted unigram+bigram dense embedding (default `dim = 64`). |
| `nlp.index(dim)` | `(int) -> vecindex` | Creates an in-memory vector similarity index. |
| `idx.add(label, vec)` | `(text, array) -> void` | Inserts a labeled vector into the index. |
| `idx.search(query[, top_k])` | `(array[, int]) -> table` | Top-K cosine similarity retrieval (`rank,label,score`). |
| `idx.search_l2(query[, top_k])` | `(array[, int]) -> table` | Top-K Euclidean nearest-neighbor search (`rank,label,distance`). |
| `idx.save(path)` / `nlp.load_index(path)` | `bool` / `vecindex` | Binary `.sidx` vector index persistence. |

---

## 4. Native Image Operations & Codec (`img`, `image`)

Built on pure-C11 RGBA pixel buffers with a built-in RFC 2083 PNG encoder and a pure-C11 PNG (DEFLATE/zlib + all 5 scanline filters), BMP, and PPM/PGM decoder.

| Function / Method | Signature | Description |
|---|---|---|
| `img.new(w, h[, r, g, b, a])` | `-> image` | Creates a solid RGBA image (default opaque black). |
| `img.load(path)` | `(text) -> image` | Loads PNG, BMP, PPM, or PGM natively. |
| `img.from_array(arr)` | `(array) -> image` | Creates image from `(H, W)` or `(H, W, 3\|4)` array (`[0,1]` or `[0,255]`). |
| `im.save_png(path)` / `im.save_ppm(path)` | `(text) -> bool` | Saves image to PNG or binary PPM. |
| `im.to_array()` | `() -> array` | Converts to `(H, W, 3)` float array in `[0, 1]`. |
| `im.to_tensor()` / `im.to_gray_tensor()` | `() -> tensor` | Converts directly to NCHW `(1, 3, H, W)` or `(1, 1, H, W)` `tensor` for `neural.conv2d`. |
| `im.width()`, `im.height()`, `im.summary()` | `int` / `text` | Image dimensions and summary. |
| `im.get_pixel(x, y)` / `im.set_pixel(x, y, r, g, b[, a])` | `list` / `void` | Pixel RGBA access (`[r, g, b, a]`). |
| `im.fill_rect(x, y, w, h, r, g, b[, a])` / `im.draw_circle(cx, cy, rad, r, g, b[, a])` | `void` | Procedural drawing primitives. |
| `im.resize(w, h)`, `im.crop(x, y, w, h)`, `im.flip_h()`, `im.flip_v()`, `im.rotate90()` | `-> image` | Geometric transformations (bilinear resize). |
| `im.grayscale()`, `im.invert()`, `im.brightness(f)`, `im.contrast(f)`, `im.threshold(t)` | `-> image` | Tone and binarization operations. |
| `im.blur([radius])`, `im.sharpen()`, `im.edges()`, `im.convolve(kernel_array)` | `-> image` | Gaussian blur, 3×3 sharpen, Sobel edge magnitude, and arbitrary 2D spatial convolution. |
| `im.histogram()` | `() -> array` | 256-bin luminance histogram. |

---

## Complete Runnable Examples

- **`examples/deep_learning/neural_workbench/`** — Autograd finite-difference gradcheck (`< 1e-11` error), 3-layer MLP on concentric rings + `.snn` save/load, Elman RNN with BPTT + gradient clipping, 4-head Mini-Transformer with residual connections + LayerNorm, and live CUDA GPU GEMM verification.
- **`examples/deep_learning/vision_cnn/`** — Pure-C11 PNG round-trip, image filters & Sobel edges, and a 2D CNN (`Conv2D → ReLU → MaxPool2D → Conv2D → ReLU → MaxPool2D → Flatten → Linear`) trained to 100% test accuracy on noisy shifted geometric images.
- **`examples/deep_learning/nlp_semantic_search/`** — Tokenization, bigrams, vocabulary encode/decode, TF-IDF, Okapi BM25 search, dense embeddings + cosine/L2 vector similarity index with `.sidx` persistence, and an end-to-end neural Attention text classifier.
