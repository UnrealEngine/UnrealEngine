// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// Exercises every boolean operator the open-only-block analysis must
// support (&&, ||, !, ==, !=). Each enable function below uses a different
// combinator of a closed-sense guard to make a disabled call safe; the
// validator must accept all of them.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] void Disabled();
bool Other();

// (A) `!IsClosed() && X` - then-arm is open because both operands must hold,
//      and `!IsClosed()=true` implies open.
[[clang::autortfm(autortfm_mode_enable)]] void A_AndOpen()
{
    if (!AutoRTFM::IsClosed() && Other())
    {
        Disabled();
    }
}

// (B) `X && !IsClosed()` - same as (A), with operands swapped.
[[clang::autortfm(autortfm_mode_enable)]] void B_AndOpenRhs()
{
    if (Other() && !AutoRTFM::IsClosed())
    {
        Disabled();
    }
}

// (C) `!(IsClosed() || X)` - by DeMorgan, equivalent to `!IsClosed() && !X`.
//      Then-arm is open because the body requires both operands false, and
//      `IsClosed()=false` is open.
[[clang::autortfm(autortfm_mode_enable)]] void C_NotOr()
{
    if (!(AutoRTFM::IsClosed() || Other()))
    {
        Disabled();
    }
}

// (D) `IsClosed() == false` - syntactic sugar for `!IsClosed()`.
[[clang::autortfm(autortfm_mode_enable)]] void D_EqFalse()
{
    if (AutoRTFM::IsClosed() == false)
    {
        Disabled();
    }
}

// (E) `IsClosed() != true` - syntactic sugar for `!IsClosed()`.
[[clang::autortfm(autortfm_mode_enable)]] void E_NeTrue()
{
    if (AutoRTFM::IsClosed() != true)
    {
        Disabled();
    }
}

// (F) `ContextStatus() != OnTrack` - on-track is closed; non-on-track is
//      open.
[[clang::autortfm(autortfm_mode_enable)]] void F_StatusNe()
{
    if (AutoRTFM::ContextStatus() != AutoRTFM::EContextStatus::OnTrack)
    {
        Disabled();
    }
}

// (G) Loop body gated by `while (!IsClosed())` - each iteration runs only
//      while open.
[[clang::autortfm(autortfm_mode_enable)]] void G_While()
{
    while (!AutoRTFM::IsClosed())
    {
        Disabled();
        break;
    }
}

// (H) Loop body gated by `for (...; !IsClosed(); ...)`.
[[clang::autortfm(autortfm_mode_enable)]] void H_For(int n)
{
    for (int i = 0; i < n && !AutoRTFM::IsClosed(); ++i)
    {
        Disabled();
    }
}

// (I) Ternary in condition position.
[[clang::autortfm(autortfm_mode_enable)]] void I_Ternary(bool flag)
{
    if (flag ? !AutoRTFM::IsClosed() : false)
    {
        Disabled();
    }
}

// (J) Indirect via local variable - the dataflow framework tracks the
//      bool's value through assignment.
[[clang::autortfm(autortfm_mode_enable)]] void J_LocalBool()
{
    bool closed = AutoRTFM::IsClosed();
    if (!closed)
    {
        Disabled();
    }
}

// (K) Path-sensitive: `if (IsClosed()) return;` early-out followed by a
//      separate `if` whose body has a disabled call. The dataflow
//      framework propagates the early-return's path condition.
[[clang::autortfm(autortfm_mode_enable)]] void K_PathSensitive(bool flag)
{
    if (AutoRTFM::IsClosed()) return;
    Other();
    if (flag)
    {
        Disabled();
    }
}

// (L) Same closed-sense guard appears twice; the second one is redundant
//      but the body in between is still open-only.
[[clang::autortfm(autortfm_mode_enable)]] void L_DoubleGuard()
{
    if (AutoRTFM::IsClosed()) return;
    if (AutoRTFM::IsClosed()) return;
    Disabled();
}

void Force(int n, bool flag)
{
    A_AndOpen();
    B_AndOpenRhs();
    C_NotOr();
    D_EqFalse();
    E_NeTrue();
    F_StatusNe();
    G_While();
    H_For(n);
    I_Ternary(flag);
    J_LocalBool();
    K_PathSensitive(flag);
    L_DoubleGuard();
}
