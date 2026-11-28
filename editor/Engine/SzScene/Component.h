#pragma once
#include "SzCore/Types.h"

namespace sz {
class GameObject;
struct ComponentTypeInfo;

class Component {
public:
    virtual ~Component() = default;
    const ComponentTypeInfo* typeInfo = nullptr;   // set by the registry factory
    GameObject* owner = nullptr;
    bool enabled = true;
};
} // namespace sz
