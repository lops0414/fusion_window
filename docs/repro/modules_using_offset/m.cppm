export module m;

export struct FacadeRoot {
    virtual ~FacadeRoot() = default;
    virtual int impl() { return 1; }
};

export struct DragTarget {
    virtual ~DragTarget() = default;
    virtual void drag() {}
};

export struct WF : DragTarget {
    int widthValue = 0;
};

export struct Comp : WF {};

export struct Opt {
    int widthValue = 0;
};

export struct Slots {};
export struct Events {};

// Real-world shape (no diamond):
//   B : FacadeRoot, Comp(->WF->DragTarget), Opt, Slots, Events
//   using WF::widthValue;   -- pulls an *indirect* base class data member
export struct B : FacadeRoot, Comp, Opt, Slots, Events {
    using WF::widthValue;
};
