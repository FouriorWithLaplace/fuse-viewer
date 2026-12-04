#pragma once
#include "Model/NodeGraph.hpp"
#include <boost/json.hpp>

namespace fuse::graphJson {
boost::json::value encode(const PinValue&);
PinValue decodeValue(const boost::json::value&);
boost::json::object fields(const PinValue::Fields&);
PinValue::Fields decodeFields(const boost::json::value&);
boost::json::array position(Position);
Position decodePosition(const boost::json::value&);
boost::json::array endpoint(const PinEndpoint&);
boost::json::object mapping(const PinMapping&);
std::vector<NodeLink> decodeLinks(const boost::json::value&);
std::vector<PinMapping> decodeMappings(const boost::json::value&);
Pins decodePins(const boost::json::value&);
NodePorts decodePorts(const boost::json::value&);
boost::json::object encode(const NodeGraph&);
GraphDocument decode(const boost::json::value&);
}
