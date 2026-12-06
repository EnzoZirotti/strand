# Native NLP, Vector Search & Neural Text Classifier (`nlp_semantic_search`)

End-to-end natural language processing, information retrieval, and neural text classification in Strand (zero external dependencies).

## What It Demonstrates

1. **Text Processing & Vocabulary** — `nlp.tokenize`, `nlp.ngrams`, `nlp.word_freq`, and `nlp.vocab()` with `fit`, `encode`, and `decode`.
2. **Information Retrieval** — L2-normalized sublinear `tfidf` / `tfidf_query` cosine similarity and Okapi `nlp.bm25_search`.
3. **Dense Embeddings & Vector Search** — `vocab.embed(text, dim)` indexed into `nlp.index(dim)` for top-K `search` (cosine) and `search_l2` (Euclidean), with binary `.sidx` `save` / `nlp.load_index` persistence.
4. **Neural Text Classifier** — Trains `neural.embedding → neural.attention(16, 4) + residual → neural.layernorm → mean_axis → neural.linear` end-to-end on encoded vocabulary IDs to classify unseen queries across 3 technical domains.

## Run

```bash
strandc examples/deep_learning/nlp_semantic_search/main.strand -o nlp_semantic_search
./nlp_semantic_search
```
