#include "SzActor.h"
class Spinner : public AActor {
    void Tick(SzFrame& frame) override { frame.rotation.y += 45 * frame.deltaTime; }
};
SZ_ACTOR(Spinner)
