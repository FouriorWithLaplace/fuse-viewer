#pragma once
#include "Model/GraphEngine.hpp"

namespace fuse {
class VscSession {
public:
    VscSession() = default;
    ~VscSession();
    VscSession(const VscSession&) = delete;
    VscSession& operator=(const VscSession&) = delete;

    GraphMetadata prepare();
    PinValue::Fields calculate(NodeKind, Configuration, const PinValue::Fields&);
    GraphDocument migrateGraphDocument(PinValue legacyDocument);

private:
    PinValue exchange(const PinValue::Fields&);
    void start();
    void stop();
    int socket_ = -1;
    int pid_ = -1;
};
}
