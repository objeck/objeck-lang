/***************************************************************************
 * Objeck entry points of the native TF-IDF counting (System.NLP.TF_IDF). Included by sparse_api.h.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 * BSD 3-clause license, as the rest of the library.
 ***************************************************************************/

// Stateless: every call carries what it needs (the documents, and for a transform the vocabulary as
// one string, a term per line), so there is no handle to close. The documents are copied out of the
// VM first and the counting runs parked, on the copies.

#ifndef __OBJK_TEXTVEC_API_H__
#define __OBJK_TEXTVEC_API_H__

#include "textvec.h"

namespace objk_text_api {

// the String[] behind argument `index` copied out; false for Nil, or a Nil element
static bool Docs(VMContext& context, size_t index, std::vector<objk_text::Str>& docs) {
  size_t* holder = APITools_GetArrayRef(context, index, APITOOLS_STRING_ARRAY);
  if(!holder) {
    return false;
  }
  size_t* array = (size_t*)holder[0];
  if(!array) {
    return false;
  }
  const size_t n = array[0];
  docs.clear();
  docs.reserve(n);
  for(size_t i = 0; i < n; ++i) {
    size_t* str = (size_t*)array[3 + i];
    if(!str) {
      return false;
    }
    size_t* chars = (size_t*)str[0];
    if(!chars) {
      docs.push_back(objk_text::Str());
    } else {
      // the text is the first @pos characters (str[2]), as String->Size() answers; @max (str[1]) is the
      // capacity and can hold more after a NUL. Never past the backing array either
      const size_t length = std::min<size_t>((size_t)str[2], (size_t)chars[0]);
      docs.push_back(objk_text::Str((const wchar_t*)(chars + ARRAY_HEADER_OFFSET), length));
    }
  }
  return true;
}

static objk_text::Options OptionsArg(VMContext& context, size_t first) {
  objk_text::Options o;
  o.sk_tokens = APITools_GetIntValue(context, first) != 0;
  o.min_n = (int)std::min<size_t>(APITools_GetIntValue(context, first + 1), 1000);
  o.max_n = (int)std::min<size_t>(APITools_GetIntValue(context, first + 2), 1000);
  o.min_df = (int)std::min<size_t>(APITools_GetIntValue(context, first + 3), 2000000000);
  o.max_features = (long)std::min<size_t>(APITools_GetIntValue(context, first + 4), 2000000000);
  return o;
}

static void HolderSet(VMContext& context, size_t index, size_t kind, size_t* array) {
  size_t* holder = APITools_GetArrayRef(context, index, kind);
  APITOOLS_ARGS_OK;
  if(holder) {
    holder[0] = (size_t)array;
    APITools_SetObjectValue(context, (int)index, holder);
  }
}

}  // namespace objk_text_api

extern "C" {

// ml_tf_fit(ret String terms; Int[] df holder, String[] docs, sk, min_n, max_n, min_df, max_features)
// the vocabulary, one term per line in index order (Nil when refused); df gets each term's document frequency
OBJK_SPARSE_EXPORT void ml_tf_fit(VMContext& context) {
  APITools_SetObjectValue(context, 0, nullptr);
  objk_text_api::HolderSet(context, 1, APITOOLS_INT_ARRAY, nullptr);
  std::vector<objk_text::Str> docs;
  if(!objk_text_api::Docs(context, 2, docs)) {
    objk_sparse_api::SpSetError("the documents are Nil or hold a Nil");
    return;
  }
  const objk_text::Options opt = objk_text_api::OptionsArg(context, 3);
  if(opt.min_n < 1 || opt.max_n < opt.min_n || opt.min_df < 1) {
    objk_sparse_api::SpSetError("bad n-gram range or min_df");
    return;
  }
  objk_text::FitResult fit;
  std::string err;
  try {
    APITools_Parked parked(context);
    objk_text::Fit(docs, opt, fit, err);
  } catch(...) {
    objk_sparse_api::SpSetError("out of memory");
    return;
  }
  std::wstring text;
  for(size_t t = 0; t < fit.terms.size(); ++t) {
    if(t > 0) {
      text.push_back(L'\n');
    }
    text += fit.terms[t];
  }
  size_t* df = APITools_MakeIntArray(context, fit.df.size());
  for(size_t t = 0; t < fit.df.size(); ++t) {
    df[3 + t] = (size_t)fit.df[t];
  }
  objk_text_api::HolderSet(context, 1, APITOOLS_INT_ARRAY, df);
  APITools_SetStringValue(context, 0, text);
}

// ml_tf_transform(ret Int ok; Int[] indptr holder, Int[] indices holder, Float[] values holder,
//                 String[] docs, String terms, Float[] idf, sk, min_n, max_n, sublinear, l2)
OBJK_SPARSE_EXPORT void ml_tf_transform(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  objk_text_api::HolderSet(context, 1, APITOOLS_INT_ARRAY, nullptr);
  objk_text_api::HolderSet(context, 2, APITOOLS_INT_ARRAY, nullptr);
  objk_text_api::HolderSet(context, 3, APITOOLS_FLOAT_ARRAY, nullptr);
  std::vector<objk_text::Str> docs;
  if(!objk_text_api::Docs(context, 4, docs)) {
    objk_sparse_api::SpSetError("the documents are Nil or hold a Nil");
    return;
  }
  const wchar_t* terms_c = APITools_GetStringValue(context, 5);
  std::wstring terms_text = terms_c ? terms_c : L"";
  const double* idf_p = nullptr;
  int64_t idf_n = 0;
  if(!objk_sparse_api::SpFloatArg(context, 6, idf_p, idf_n)) {
    objk_sparse_api::SpSetError("the idf array is Nil");
    return;
  }
  std::vector<double> idf(idf_p, idf_p + idf_n);
  objk_text::Options opt;
  opt.sk_tokens = APITools_GetIntValue(context, 7) != 0;
  opt.min_n = (int)std::min<size_t>(APITools_GetIntValue(context, 8), 1000);
  opt.max_n = (int)std::min<size_t>(APITools_GetIntValue(context, 9), 1000);
  const bool sublinear = APITools_GetIntValue(context, 10) != 0;
  const bool l2 = APITools_GetIntValue(context, 11) != 0;

  std::vector<objk_text::Str> terms;
  if(!terms_text.empty()) {
    size_t b = 0;
    for(;;) {
      const size_t e = terms_text.find(L'\n', b);
      terms.push_back(terms_text.substr(b, e == std::wstring::npos ? std::wstring::npos : e - b));
      if(e == std::wstring::npos) {
        break;
      }
      b = e + 1;
    }
  }
  if((int64_t)terms.size() != idf_n || opt.min_n < 1 || opt.max_n < opt.min_n) {
    objk_sparse_api::SpSetError("the vocabulary and the idf differ in length, or the n-gram range is bad");
    return;
  }
  objk_text::Rows rows;
  try {
    APITools_Parked parked(context);
    objk_text::Vocab vocab;
    objk_text::BuildVocab(terms, vocab);
    objk_text::Transform(docs, vocab, idf, opt, sublinear, l2, rows);
  } catch(...) {
    objk_sparse_api::SpSetError("out of memory");
    return;
  }
  size_t* indptr = APITools_MakeIntArray(context, rows.indptr.size());
  for(size_t i = 0; i < rows.indptr.size(); ++i) {
    indptr[3 + i] = (size_t)rows.indptr[i];
  }
  objk_text_api::HolderSet(context, 1, APITOOLS_INT_ARRAY, indptr);
  size_t* indices = APITools_MakeIntArray(context, rows.indices.size());
  for(size_t i = 0; i < rows.indices.size(); ++i) {
    indices[3 + i] = (size_t)rows.indices[i];
  }
  objk_text_api::HolderSet(context, 2, APITOOLS_INT_ARRAY, indices);
  size_t* values = APITools_MakeFloatArray(context, rows.values.size());
  std::copy(rows.values.begin(), rows.values.end(), (double*)(values + 3));
  objk_text_api::HolderSet(context, 3, APITOOLS_FLOAT_ARRAY, values);
  APITools_SetIntValue(context, 0, 1);
}

}  // extern "C"

#endif
