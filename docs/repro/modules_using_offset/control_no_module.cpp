// Control: identical code shape, but compiled WITHOUT modules (single TU).
#include <stdio.h>

struct FacadeRoot {
    virtual ~FacadeRoot() = default;
    virtual int impl() { return 1; }
};

struct DragTarget {
    virtual ~DragTarget() = default;
    virtual void drag() {}
};

struct WF : DragTarget {
    int widthValue = 0;
};

struct Comp : WF {};

struct Opt {
    int widthValue = 0;
};

struct Slots {};
struct Events {};

struct B : FacadeRoot, Comp, Opt, Slots, Events {
    using WF::widthValue;
};

int main() {
    B b{};
    WF& wf = static_cast<WF&>(b);
    printf("b=%p wf=%p bw=%p wfw=%p deltaB=%lld deltaWF=%lld\n",
        (void*)&b, (void*)&wf, (void*)&b.widthValue, (void*)&wf.widthValue,
        (long long)((char*)&b.widthValue - (char*)&b),
        (long long)((char*)&wf.widthValue - (char*)&wf));
    b.widthValue = 240;
    printf("after: viaUsing=%d viaBase=%d\n", b.widthValue, wf.widthValue);
    return 0;
}
