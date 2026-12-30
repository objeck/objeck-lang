#!/usr/bin/env python3
"""Writes the two graphs local_models_store.obs reads for the files they keep weights in, as
the protobuf library encodes them.

    embedded.onnx     its weights inside it, and an intermediate tensor named "location",
                      whose value_info has the tag a tensor's external data has: it names no
                      file
    everywhere.onnx   a tensor kept outside in each place onnx.proto can put one, after a
                      tensor whose bytes are longer than what is read at a time

    python gen_store_graphs.py     # needs onnx
"""

import os

import onnx
from onnx import TensorProto, helper

HERE = os.path.dirname(os.path.abspath(__file__))


def embedded_weights(name, size):
    return helper.make_tensor(name, TensorProto.UINT8, [size], bytes(size), raw=True)


def outside(path):
    tensor = TensorProto(name=path, data_type=TensorProto.UINT8, dims=[1],
                         data_location=TensorProto.EXTERNAL)
    entry = tensor.external_data.add()
    entry.key, entry.value = "location", path + ".bin"
    entry = tensor.external_data.add()
    entry.key, entry.value = "offset", "0"
    return tensor


def location_info():
    return helper.make_tensor_value_info("location", TensorProto.UINT8, [2])


def save(name, model):
    with open(os.path.join(HERE, name), "wb") as out:
        out.write(model.SerializeToString(deterministic=True))


def embedded():
    graph = helper.make_graph(
        [helper.make_node("Identity", ["w"], ["location"]), helper.make_node("Identity", ["location"], ["y"])],
        "embedded", [], [helper.make_tensor_value_info("y", TensorProto.UINT8, [2])],
        [embedded_weights("w", 2)], value_info=[location_info()])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)])
    model.ir_version = 8
    onnx.checker.check_model(model)
    save("embedded.onnx", model)


def everywhere():
    model = onnx.ModelProto(ir_version=9)
    graph = model.graph
    graph.name = "everywhere"
    graph.initializer.add().CopyFrom(embedded_weights("long", 40000))
    graph.initializer.add().CopyFrom(outside("initializer"))
    sparse = graph.sparse_initializer.add()
    sparse.values.CopyFrom(outside("sparse_values"))
    sparse.indices.CopyFrom(outside("sparse_indices"))
    graph.value_info.add().CopyFrom(location_info())

    attributes = graph.node.add(op_type="Anything", doc_string="see README.md").attribute
    attributes.add(name="t").t.CopyFrom(outside("attribute"))
    attributes.add(name="tensors").tensors.add().CopyFrom(outside("attribute_list"))
    attributes.add(name="sparse").sparse_tensor.values.CopyFrom(outside("attribute_sparse"))
    attributes.add(name="sparses").sparse_tensors.add().values.CopyFrom(outside("attribute_sparse_list"))
    attributes.add(name="g").g.initializer.add().CopyFrom(outside("subgraph"))
    attributes.add(name="graphs").graphs.add().initializer.add().CopyFrom(outside("subgraph_list"))

    function = model.functions.add(name="f", domain="local")
    function.node.add(op_type="Constant").attribute.add(name="value").t.CopyFrom(outside("function"))
    function.attribute_proto.add(name="default").t.CopyFrom(outside("function_default"))

    training = model.training_info.add()
    training.initialization.initializer.add().CopyFrom(outside("initialization"))
    training.algorithm.initializer.add().CopyFrom(outside("algorithm"))

    # a pair of strings that is no tensor's: a property of the model
    helper.set_model_props(model, {"location": "Denver"})
    save("everywhere.onnx", model)


if __name__ == "__main__":
    embedded()
    everywhere()
