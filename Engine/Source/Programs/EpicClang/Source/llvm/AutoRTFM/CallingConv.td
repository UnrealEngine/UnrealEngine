// Everything but 3 registers are saved and the frame pointer.
def CSR_64_AutoRTFM_Access : CalleeSavedRegs<(sub (add CSR_64_AllRegs), (add RAX, RCX, R11, RBP), (sequence "XMM%u", 0, 5))>;
