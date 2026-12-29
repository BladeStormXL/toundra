#pragma once

#include "engine/base/RefCount.h"

/// A text kept once for the whole program, in memory that lasts until its end.
class RCString : public TRefCnt {
    public:
    const char* m_str;

    RCString();
    ~RCString() override;
    void Copy(const RCString& source);
    void Copy(const char* source);
};
