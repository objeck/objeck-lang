/***************************************************************************
 * Whether a YOLO graph gives each class as a probability or as a logit, read
 * from the graph: for API.Onnx's YoloSession, whose decode applies a sigmoid
 * to logits only. ONNX Runtime does not show a graph's nodes, so the model
 * file's protobuf is read, the initializers (the weights) passed over.
 *
 * Free of ONNX Runtime and OpenCV.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#ifndef __YOLO_SCORES_H__
#define __YOLO_SCORES_H__

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// a protobuf varint; false at the end of the stream or when it is not one
static bool yolo_graph_varint(std::istream& in, uint64_t& value) {
   value = 0;
   for(int shift = 0; shift < 64; shift += 7) {
      const int byte = in.get();
      if(byte < 0) {
         return false;
      }
      value |= (uint64_t)(byte & 0x7f) << shift;
      if((byte & 0x80) == 0) {
         return true;
      }
   }
   return false;
}

// The next length delimited field of the message that ends at 'end': its number and length,
// the stream left at its first byte. Fields of other kinds are passed over
static bool yolo_graph_field(std::istream& in, uint64_t end, uint64_t& number, uint64_t& length) {
   while((uint64_t)in.tellg() < end) {
      uint64_t key;
      if(!yolo_graph_varint(in, key)) {
         return false;
      }
      number = key >> 3;
      switch(key & 7) {
      case 0: {
         uint64_t unused;
         if(!yolo_graph_varint(in, unused)) {
            return false;
         }
         break;
      }
      case 1:
         in.seekg(8, std::ios::cur);
         break;
      case 5:
         in.seekg(4, std::ios::cur);
         break;
      case 2: {
         if(!yolo_graph_varint(in, length)) {
            return false;
         }
         const uint64_t at = (uint64_t)in.tellg();
         return at <= end && length <= end - at;
      }
      default:
         return false;
      }
   }
   return false;
}

static bool yolo_graph_text(std::istream& in, uint64_t length, std::string& text) {
   // a name or an operator is short; anything longer is not one
   if(length > 65536) {
      return false;
   }
   text.resize((size_t)length);
   return length == 0 || (bool)in.read(&text[0], (std::streamsize)length);
}

struct YoloGraphNode {
   std::string op;
   std::vector<std::string> inputs;
};

// True when a Sigmoid or a Softmax leads to the model's first output through nothing but
// operators that move numbers without changing them (Concat, Reshape, Transpose, Split and
// their like). False when none does, and when the file is not an ONNX model that can be read
static bool yolo_graph_gives_probabilities(const std::filesystem::path& path) {
   std::ifstream in(path, std::ios::binary);
   if(!in) {
      return false;
   }
   in.seekg(0, std::ios::end);
   const uint64_t size = (uint64_t)in.tellg();
   in.seekg(0, std::ios::beg);

   std::vector<YoloGraphNode> nodes;
   std::unordered_map<std::string, size_t> made_by;
   std::string output;

   uint64_t number, length;
   while(yolo_graph_field(in, size, number, length)) {
      const uint64_t after = (uint64_t)in.tellg() + length;
      // ModelProto's graph
      if(number == 7) {
         uint64_t field, field_length;
         while(yolo_graph_field(in, after, field, field_length)) {
            const uint64_t field_end = (uint64_t)in.tellg() + field_length;
            // GraphProto's node
            if(field == 1) {
               YoloGraphNode node;
               uint64_t part, part_length;
               while(yolo_graph_field(in, field_end, part, part_length)) {
                  const uint64_t part_end = (uint64_t)in.tellg() + part_length;
                  std::string text;
                  // NodeProto's input, output and op_type
                  if((part == 1 || part == 2 || part == 4) && yolo_graph_text(in, part_length, text)) {
                     if(part == 1) {
                        node.inputs.push_back(text);
                     }
                     else if(part == 2) {
                        made_by[text] = nodes.size();
                     }
                     else {
                        node.op = text;
                     }
                  }
                  in.seekg((std::streamoff)part_end);
               }
               nodes.push_back(node);
            }
            // GraphProto's output, a ValueInfoProto: the first one's name
            else if(field == 12 && output.empty()) {
               uint64_t part, part_length;
               while(yolo_graph_field(in, field_end, part, part_length)) {
                  const uint64_t part_end = (uint64_t)in.tellg() + part_length;
                  if(part == 1 && !yolo_graph_text(in, part_length, output)) {
                     return false;
                  }
                  in.seekg((std::streamoff)part_end);
               }
            }
            in.seekg((std::streamoff)field_end);
         }
      }
      in.seekg((std::streamoff)after);
   }

   static const std::unordered_set<std::string> carries_first = {
      "Cast", "Clip", "DequantizeLinear", "Expand", "Flatten", "Gather", "Identity", "QuantizeLinear",
      "Reshape", "Slice", "Split", "Squeeze", "Transpose", "Unsqueeze"
   };

   std::vector<std::string> open{ output };
   std::unordered_set<std::string> seen;
   while(!open.empty()) {
      const std::string name = open.back();
      open.pop_back();
      if(!seen.insert(name).second) {
         continue;
      }

      const auto found = made_by.find(name);
      if(found == made_by.end() || found->second >= nodes.size()) {
         continue;
      }

      const YoloGraphNode& node = nodes[found->second];
      if(node.op == "Sigmoid" || node.op == "Softmax") {
         return true;
      }
      if(node.op == "Concat") {
         open.insert(open.end(), node.inputs.begin(), node.inputs.end());
      }
      else if(carries_first.count(node.op) > 0 && !node.inputs.empty()) {
         open.push_back(node.inputs[0]);
      }
   }

   return false;
}

#endif
