#pragma once

//
// Which operators a model file uses, read from the file itself: ONNX Runtime does not say
// what nodes a session holds.
//
// The one question asked today is whether a decoder uses GroupQueryAttention. With
// DirectML (ONNX Runtime 1.22), that operator given a KV cache that grows, as
// token_generator.h grows it, returns wrong logits without an error, so such a session's
// generator runs the whole sequence for every token instead.
//
// The file is a protobuf message. Only the fields on the way to a node's operator are
// read; everything else, the weights included, is seeked over.
//
//   ModelProto.graph (7)  ->  GraphProto.node (1)  ->  NodeProto.op_type (4)
//                                                      NodeProto.attribute (5)
//                                                        -> AttributeProto.g (6), graphs (11)
//   ModelProto.functions (25)  ->  FunctionProto.node (7)
//
// A file in ONNX Runtime's own format (.ort, a flatbuffer marked "ORTM") is not walked: the
// operator's name anywhere in it counts. A mistake that way costs speed, not a wrong answer.
//
// The other question is which files beside the model hold its tensors (model_cache.h):
//
//   GraphProto.initializer (5), sparse_initializer (15)  ->  TensorProto.external_data (13)
//   AttributeProto.t (5), tensors (10), sparse_tensor (22), sparse_tensors (23)
//   SparseTensorProto.values (1), indices (2)
//
// an entry of external_data being a key (1) and a value (2), the key "location" naming the file.
//

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace graph_scan {

enum Message { MODEL, GRAPH, NODE, ATTRIBUTE, FUNCTION };

static bool read_varint(std::ifstream& file, uint64_t end, uint64_t& value) {
   value = 0;
   for(int shift = 0; shift < 64; shift += 7) {
      if((uint64_t)file.tellg() >= end) {
         return false;
      }
      const int byte = file.get();
      if(byte < 0) {
         return false;
      }
      value |= (uint64_t)(byte & 0x7f) << shift;
      if(!(byte & 0x80)) {
         return true;
      }
   }
   return false;
}

// Whether the message from the file's position to 'end' holds a node with the operator.
// A file that is not what it should be is read no further, and answers no.
static bool uses(std::ifstream& file, uint64_t end, Message message, const std::string& op, int depth) {
   while(file && (uint64_t)file.tellg() < end) {
      uint64_t key = 0;
      if(!read_varint(file, end, key)) {
         return false;
      }
      const uint64_t field = key >> 3;
      uint64_t length = 0;
      switch(key & 7) {
      case 0:   // a number
         if(!read_varint(file, end, length)) {
            return false;
         }
         continue;
      case 1:   // 8 bytes
         file.seekg(8, std::ios::cur);
         continue;
      case 5:   // 4 bytes
         file.seekg(4, std::ios::cur);
         continue;
      case 2:   // a length, then that many bytes
         if(!read_varint(file, end, length) || length > end - (uint64_t)file.tellg()) {
            return false;
         }
         break;
      default:
         return false;
      }

      const uint64_t next = (uint64_t)file.tellg() + length;
      int inner = -1;
      if(message == MODEL && field == 7) {
         inner = GRAPH;
      }
      else if(message == GRAPH && field == 1) {
         inner = NODE;
      }
      else if(message == NODE && field == 5) {
         inner = ATTRIBUTE;
      }
      else if(message == ATTRIBUTE && (field == 6 || field == 11)) {
         inner = GRAPH;
      }
      else if(message == MODEL && field == 25) {
         inner = FUNCTION;
      }
      else if(message == FUNCTION && field == 7) {
         inner = NODE;
      }
      else if(message == NODE && field == 4 && length == op.size()) {
         std::string name((size_t)length, '\0');
         file.read(&name[0], (std::streamsize)length);
         if(name == op) {
            return true;
         }
      }

      if(inner >= 0 && depth < 32 && uses(file, next, (Message)inner, op, depth + 1)) {
         return true;
      }
      file.seekg((std::streamoff)next, std::ios::beg);
   }
   return false;
}

// The messages on the way to a tensor's external data
enum Holder { IN_MODEL, IN_GRAPH, IN_NODE, IN_ATTRIBUTE, IN_FUNCTION, IN_SPARSE, IN_TENSOR, IN_ENTRY };

// which message the field of one holds, or -1 for one that holds no tensor
static int held_by(Holder holder, uint64_t field) {
   switch(holder) {
   case IN_MODEL:
      return field == 7 ? IN_GRAPH : field == 25 ? IN_FUNCTION : -1;
   case IN_GRAPH:
      return field == 1 ? IN_NODE : field == 5 ? IN_TENSOR : field == 15 ? IN_SPARSE : -1;
   case IN_NODE:
      return field == 5 ? IN_ATTRIBUTE : -1;
   case IN_FUNCTION:
      return field == 7 ? IN_NODE : -1;
   case IN_ATTRIBUTE:
      return field == 6 || field == 11 ? IN_GRAPH : field == 5 || field == 10 ? IN_TENSOR :
             field == 22 || field == 23 ? IN_SPARSE : -1;
   case IN_SPARSE:
      return field == 1 || field == 2 ? IN_TENSOR : -1;
   case IN_TENSOR:
      return field == 13 ? IN_ENTRY : -1;
   default:
      return -1;
   }
}

// Adds to 'files' the locations of the external data of the message from the file's position
// to 'end'. false when the message is not what it should be, and the list then is not whole.
static bool external_files(std::ifstream& file, uint64_t end, Holder holder, std::vector<std::string>& files, int depth) {
   std::string key_text;
   std::string value_text;
   while(file && (uint64_t)file.tellg() < end) {
      uint64_t key = 0;
      if(!read_varint(file, end, key)) {
         return false;
      }
      const uint64_t field = key >> 3;
      uint64_t length = 0;
      switch(key & 7) {
      case 0:
         if(!read_varint(file, end, length)) {
            return false;
         }
         continue;
      case 1:
      case 5:
         length = (key & 7) == 1 ? 8 : 4;
         if(length > end - (uint64_t)file.tellg()) {
            return false;
         }
         file.seekg((std::streamoff)length, std::ios::cur);
         continue;
      case 2:
         if(!read_varint(file, end, length) || length > end - (uint64_t)file.tellg()) {
            return false;
         }
         break;
      default:
         return false;
      }

      const uint64_t next = (uint64_t)file.tellg() + length;
      if(holder == IN_ENTRY) {
         if(field == 1 || field == 2) {
            if(length > 4096) {
               return false;
            }
            std::string text((size_t)length, '\0');
            if(length && !file.read(&text[0], (std::streamsize)length)) {
               return false;
            }
            (field == 1 ? key_text : value_text) = text;
         }
      }
      else {
         const int inner = held_by(holder, field);
         if(inner >= 0) {
            if(depth >= 32 || !external_files(file, next, (Holder)inner, files, depth + 1)) {
               return false;
            }
         }
      }
      file.seekg((std::streamoff)next, std::ios::beg);
   }
   if(holder == IN_ENTRY && key_text == "location" &&
      std::find(files.begin(), files.end(), value_text) == files.end()) {
      files.push_back(value_text);
   }
   return (bool)file && (uint64_t)file.tellg() == end;
}

// Whether the bytes of 'text' are anywhere in the file
static bool holds(std::ifstream& file, const std::string& text) {
   const size_t block = 1 << 20;
   std::vector<char> data(block + text.size());
   size_t kept = 0;   // the end of the block before, so a match across the two is seen
   while(file && !text.empty()) {
      file.read(data.data() + kept, (std::streamsize)block);
      const size_t filled = kept + (size_t)file.gcount();
      if(std::search(data.begin(), data.begin() + filled, text.begin(), text.end()) != data.begin() + filled) {
         return true;
      }
      kept = std::min(filled, text.size() - 1);
      std::memmove(data.data(), data.data() + filled - kept, kept);
   }
   return false;
}

}

// Whether the model file has a node with this operator, in its graph or a subgraph
template<typename Path>
static bool model_uses_operator(const Path& path, const std::string& op) {
   std::ifstream file(std::filesystem::path(path), std::ios::binary);
   if(!file) {
      return false;
   }
   file.seekg(0, std::ios::end);
   const std::streamoff size = file.tellg();
   if(size <= 0) {
      return false;
   }
   file.seekg(0, std::ios::beg);

   char start[8] = {};
   file.read(start, sizeof(start));
   const bool ort_format = file.gcount() == sizeof(start) && std::string(start + 4, 4) == "ORTM";
   file.clear();
   file.seekg(0, std::ios::beg);
   return ort_format ? graph_scan::holds(file, op) : graph_scan::uses(file, (uint64_t)size, graph_scan::MODEL, op, 0);
}
