import m;
#include <stdio.h>
#include <type_traits>

// Identity check: the member-pointer type is *correct*; only the address is wrong.
static_assert(std::is_same_v<decltype(&B::widthValue), int WF::*>,
    "B::widthValue must resolve to WF::widthValue (member-pointer identity)");

int main() {
    B b{};
    WF& wf = static_cast<WF&>(b);
    printf("sizeof(B)=%zu sizeof(WF)=%zu\n", sizeof(B), sizeof(WF));
    printf("b=%p wf=%p bw=%p wfw=%p deltaB=%lld deltaWF=%lld\n",
        (void*)&b, (void*)&wf, (void*)&b.widthValue, (void*)&wf.widthValue,
        (long long)((char*)&b.widthValue - (char*)&b),
        (long long)((char*)&wf.widthValue - (char*)&wf));
    b.widthValue = 240;
    printf("after: viaUsing=%d viaBase=%d\n", b.widthValue, wf.widthValue);
    return 0;
}
