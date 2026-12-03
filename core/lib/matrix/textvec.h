/***************************************************************************
 * Native term counting for System.NLP.TF_IDF: tokenise, form word n-grams, count, build the
 * vocabulary and the sparse TF-IDF rows. No VM dependency; textvec_api.h is the binding.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 * BSD 3-clause license, as the rest of the library.
 ***************************************************************************/

// This is the Objeck code of nlp.obs ported line for line, not a reimplementation of
// scikit-learn: Tokenizer->WordTokenize / SimpleWordTokenize (with their IsLetter, IsJoiner and
// IsUnicodePunctuation rules), String->ToLower (ASCII only), TF_IDF->Terms (n-grams of min_n to max_n
// words, shortest first), Fit (first-seen order, min_df, max_features with ties to the term seen first)
// and Transform (a share added per occurrence, sublinear_tf, idf, unit length). A test compares the two
// on many texts, so a change to either side shows. Stemming and stopword removal stay in Objeck.
//
// Characters are wchar_t, as the VM's are, so the rules see the same code units the Objeck code does.

#ifndef __OBJK_TEXTVEC_H__
#define __OBJK_TEXTVEC_H__

#include "sparse.h"
#include <unordered_map>

namespace objk_text {

using objk_sparse::ForBlocks;

typedef std::wstring Str;

static inline bool IsDigitC(wchar_t c) { return c >= L'0' && c <= L'9'; }

static inline bool IsUnicodePunctuation(long code) {
  return (code >= 0x00A1 && code <= 0x00BF) || code == 0x00D7 || code == 0x00F7 ||
         (code >= 0x2000 && code <= 0x206F) || (code >= 0x20A0 && code <= 0x20CF) ||
         (code >= 0x2190 && code <= 0x2BFF) || (code >= 0x3000 && code <= 0x303F) ||
         (code >= 0xFF01 && code <= 0xFF0F) || (code >= 0xFF1A && code <= 0xFF20) ||
         (code >= 0xFF3B && code <= 0xFF40) || (code >= 0xFF5B && code <= 0xFF65) ||
         (code >= 0xFE30 && code <= 0xFE4F) || (code >= 0x1F000 && code <= 0x1FAFF);
}

static inline bool IsSpaceC(long code) {
  return code <= 32 || code == 0x00A0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200A) ||
         code == 0x2028 || code == 0x2029 || code == 0x202F || code == 0x205F || code == 0x3000;
}

static inline bool IsLetter(wchar_t c) {
  if((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) {
    return true;
  }
  const long code = (long)c;
  return code > 127 && !IsUnicodePunctuation(code) && !IsSpaceC(code);
}

static inline bool IsWordChar(wchar_t c) { return IsDigitC(c) || IsLetter(c); }

static inline bool IsJoiner(wchar_t prev, wchar_t c, wchar_t next) {
  if(c == L'\'' || (long)c == 0x2019) {
    return IsLetter(prev) && IsLetter(next);
  }
  if(c == L'-') {
    return IsWordChar(prev) && IsWordChar(next);
  }
  if(c == L'.' || c == L',') {
    return IsDigitC(prev) && IsDigitC(next);
  }
  return false;
}

static inline void Lower(Str& s) {
  for(size_t i = 0; i < s.size(); ++i) {
    const long c = (long)s[i];
    if(c > 64 && c < 91) {
      s[i] = (wchar_t)(c + 32);
    }
  }
}

// Tokenizer->SimpleWordTokenize (sk) or WordTokenize, each word lowercased
static inline void Tokenize(const wchar_t* s, size_t n, bool sk, std::vector<Str>& out) {
  out.clear();
  size_t i = 0;
  if(sk) {
    while(i < n) {
      if(IsWordChar(s[i]) || s[i] == L'_') {
        const size_t start = i;
        while(i < n && (IsWordChar(s[i]) || s[i] == L'_')) {
          ++i;
        }
        if(i - start >= 2) {
          out.push_back(Str(s + start, i - start));
        }
      } else {
        ++i;
      }
    }
  } else {
    while(i < n) {
      if(IsWordChar(s[i])) {
        const size_t start = i;
        ++i;
        bool scanning = true;
        while(scanning && i < n) {
          if(IsWordChar(s[i])) {
            ++i;
          } else if(i + 1 < n && IsJoiner(s[i - 1], s[i], s[i + 1])) {
            i += 2;
          } else {
            scanning = false;
          }
        }
        out.push_back(Str(s + start, i - start));
      } else {
        ++i;
      }
    }
  }
  for(size_t k = 0; k < out.size(); ++k) {
    Lower(out[k]);
  }
}

struct Options {
  bool sk_tokens;
  int min_n, max_n;
  int min_df;
  long max_features;
  Options() : sk_tokens(false), min_n(1), max_n(1), min_df(1), max_features(0) {}
};

// a term is its words' ids, four bytes each
static inline void AppendId(std::string& key, uint32_t id) {
  key.append((const char*)&id, 4);
}

struct TermStat {
  long df;
  long total;
  long last_doc;
  long order;
  std::vector<uint32_t> words;
};

// Result of Fit: the vocabulary, one term per line in index order, and each term's document frequency
struct FitResult {
  std::vector<Str> terms;
  std::vector<long> df;
};

static inline bool Fit(const std::vector<Str>& docs, const Options& opt, FitResult& out, std::string& err) {
  std::unordered_map<Str, uint32_t> dict;
  std::vector<Str> dict_words;
  std::unordered_map<std::string, TermStat> stats;
  std::vector<const std::string*> by_order;
  std::vector<std::vector<uint32_t>> order_words;
  std::vector<Str> words;
  std::vector<uint32_t> ids;
  std::string key;
  long next_order = 0;

  for(size_t d = 0; d < docs.size(); ++d) {
    Tokenize(docs[d].c_str(), docs[d].size(), opt.sk_tokens, words);
    ids.clear();
    for(size_t w = 0; w < words.size(); ++w) {
      std::unordered_map<Str, uint32_t>::iterator it = dict.find(words[w]);
      if(it == dict.end()) {
        it = dict.insert(std::make_pair(words[w], (uint32_t)dict_words.size())).first;
        dict_words.push_back(words[w]);
      }
      ids.push_back(it->second);
    }
    const long m = (long)ids.size();
    for(int n = opt.min_n; n <= opt.max_n; ++n) {
      for(long i = 0; n <= m && i <= m - n; ++i) {
        key.clear();
        for(int j = 0; j < n; ++j) {
          AppendId(key, ids[(size_t)(i + j)]);
        }
        std::unordered_map<std::string, TermStat>::iterator it = stats.find(key);
        if(it == stats.end()) {
          TermStat st;
          st.df = 0;
          st.total = 0;
          st.last_doc = -1;
          st.order = next_order++;
          it = stats.insert(std::make_pair(key, st)).first;
          by_order.push_back(&it->first);
        }
        TermStat& st = it->second;
        st.total++;
        if(st.last_doc != (long)d) {
          st.last_doc = (long)d;
          st.df++;
        }
      }
    }
  }

  // candidates: seen in at least min_df documents, in first-seen order
  std::vector<const std::string*> cand;
  for(size_t k = 0; k < by_order.size(); ++k) {
    if(stats.find(*by_order[k])->second.df >= opt.min_df) {
      cand.push_back(by_order[k]);
    }
  }

  const bool limited = opt.max_features > 0 && (long)cand.size() > opt.max_features;
  long threshold = 0, ties = 0;
  if(limited) {
    std::vector<long> counts;
    for(size_t k = 0; k < cand.size(); ++k) {
      counts.push_back(stats.find(*cand[k])->second.total);
    }
    std::sort(counts.begin(), counts.end());
    threshold = counts[counts.size() - (size_t)opt.max_features];
    ties = opt.max_features;
    for(size_t k = 0; k < cand.size(); ++k) {
      if(stats.find(*cand[k])->second.total > threshold) {
        ties--;
      }
    }
  }

  for(size_t k = 0; k < cand.size(); ++k) {
    const TermStat& st = stats.find(*cand[k])->second;
    bool keep = false;
    if(!limited || st.total > threshold) {
      keep = true;
    } else if(st.total == threshold && ties > 0) {
      ties--;
      keep = true;
    }
    if(keep) {
      const std::string& kk = *cand[k];
      Str term;
      for(size_t b = 0; b < kk.size(); b += 4) {
        uint32_t id;
        std::memcpy(&id, kk.data() + b, 4);
        if(b > 0) {
          term.push_back(L' ');
        }
        term += dict_words[id];
      }
      out.terms.push_back(std::move(term));
      out.df.push_back(st.df);
    }
  }
  (void)err;
  return true;
}

// The vocabulary as the Transform side needs it: word ids and a map from a term's key to its column
struct Vocab {
  std::unordered_map<Str, uint32_t> dict;
  std::unordered_map<std::string, int32_t> index;
  int width;
  Vocab() : width(0) {}
};

static inline void BuildVocab(const std::vector<Str>& terms, Vocab& v) {
  v.width = (int)terms.size();
  std::string key;
  for(size_t t = 0; t < terms.size(); ++t) {
    key.clear();
    const Str& s = terms[t];
    size_t b = 0;
    for(;;) {
      const size_t e = s.find(L' ', b);
      const Str word = s.substr(b, e == Str::npos ? Str::npos : e - b);
      std::unordered_map<Str, uint32_t>::iterator it = v.dict.find(word);
      if(it == v.dict.end()) {
        it = v.dict.insert(std::make_pair(word, (uint32_t)v.dict.size())).first;
      }
      AppendId(key, it->second);
      if(e == Str::npos) {
        break;
      }
      b = e + 1;
    }
    v.index[key] = (int32_t)t;
  }
}

struct Rows {
  std::vector<int64_t> indptr;
  std::vector<int64_t> indices;
  std::vector<double> values;
};

// Rows of TF-IDF values, the arithmetic of TF_IDF->Transform
static inline void Transform(const std::vector<Str>& docs, const Vocab& vocab, const std::vector<double>& idf, const Options& opt, bool sublinear, bool l2, Rows& out) {
  const int64_t n = (int64_t)docs.size();
  std::vector<std::vector<int32_t>> cols((size_t)n);
  std::vector<std::vector<double>> vals((size_t)n);
  ForBlocks(n, 16, [&](int64_t lo, int64_t hi) {
    std::vector<Str> words;
    std::vector<int64_t> ids;
    std::string key;
    std::unordered_map<int32_t, double> acc;
    std::vector<int32_t> touched;
    for(int64_t d = lo; d < hi; ++d) {
      Tokenize(docs[(size_t)d].c_str(), docs[(size_t)d].size(), opt.sk_tokens, words);
      ids.clear();
      for(size_t w = 0; w < words.size(); ++w) {
        std::unordered_map<Str, uint32_t>::const_iterator it = vocab.dict.find(words[w]);
        ids.push_back(it == vocab.dict.end() ? -1 : (int64_t)it->second);
      }
      const long m = (long)ids.size();
      // the number of terms Terms() makes, found or not
      long terms_n = 0;
      for(int g = opt.min_n; g <= opt.max_n; ++g) {
        if(g <= m) {
          terms_n += m - g + 1;
        }
      }
      if(terms_n == 0) {
        continue;
      }
      const double share = sublinear ? 1.0 : 1.0 / (double)terms_n;
      acc.clear();
      touched.clear();
      for(int g = opt.min_n; g <= opt.max_n; ++g) {
        for(long i = 0; g <= m && i <= m - g; ++i) {
          key.clear();
          bool known = true;
          for(int j = 0; j < g; ++j) {
            const int64_t id = ids[(size_t)(i + j)];
            if(id < 0) {
              known = false;
              break;
            }
            AppendId(key, (uint32_t)id);
          }
          if(!known) {
            continue;
          }
          std::unordered_map<std::string, int32_t>::const_iterator it = vocab.index.find(key);
          if(it == vocab.index.end()) {
            continue;
          }
          std::unordered_map<int32_t, double>::iterator a = acc.find(it->second);
          if(a == acc.end()) {
            acc.insert(std::make_pair(it->second, share));
            touched.push_back(it->second);
          } else {
            a->second += share;
          }
        }
      }
      std::sort(touched.begin(), touched.end());
      double norm = 0.0;
      std::vector<double>& rv = vals[(size_t)d];
      for(size_t k = 0; k < touched.size(); ++k) {
        double v = acc[touched[k]];
        if(sublinear) {
          v = 1.0 + std::log(v);
        }
        v *= idf[(size_t)touched[k]];
        rv.push_back(v);
        // rounded square, then the add: the Objeck path rounds both, and a compiler
        // that fuses them (aarch64 GCC and clang do by default) differs in the last bit
        volatile double square = v * v;
        norm += square;
      }
      if(l2 && norm > 0.0) {
        norm = std::sqrt(norm);
        for(size_t k = 0; k < rv.size(); ++k) {
          rv[k] /= norm;
        }
      }
      cols[(size_t)d] = touched;
    }
  });
  out.indptr.assign((size_t)n + 1, 0);
  for(int64_t d = 0; d < n; ++d) {
    out.indptr[(size_t)d + 1] = out.indptr[(size_t)d] + (int64_t)cols[(size_t)d].size();
  }
  out.indices.resize((size_t)out.indptr[(size_t)n]);
  out.values.resize((size_t)out.indptr[(size_t)n]);
  for(int64_t d = 0; d < n; ++d) {
    int64_t p = out.indptr[(size_t)d];
    for(size_t k = 0; k < cols[(size_t)d].size(); ++k, ++p) {
      out.indices[(size_t)p] = cols[(size_t)d][k];
      out.values[(size_t)p] = vals[(size_t)d][k];
    }
  }
}

}  // namespace objk_text

#endif
