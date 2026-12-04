# CLIP merge list

`merges.txt` is CLIP's byte-pair merge list (OpenAI, MIT), byte for byte from
huggingface.co/openai/clip-vit-base-patch32 at commit 3d74acf9 (sha256 f5263931...).
The same file Winnow downloads for Custom (SAM 3) (ModelStore::Model::ClipMerges).

tst_modelmasks checks Utilities/inference/cliptokenizer.cpp against token ids from
Hugging Face's CLIP tokenizer (`tokenizers`, the tokenizer.json SAM 3 ships), for
phrases with punctuation, accents, digits, a contraction and CJK.
