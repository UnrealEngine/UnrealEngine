// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

// Exercises the open-only-block analysis across a range of flow-control
// patterns. Each enable function below uses a different guard pattern to
// make a call to a disabled function safe; the validator must accept all
// of them.
//
// Patterns intentionally NOT supported:
//  * Loop-condition guards (`while (!IsClosed()) { Disabled(); }`,
//    `for (...; !IsClosed(); ...) { Disabled(); }`, `do { Disabled(); } while (!IsClosed());`).
//    The terminator scan only recognizes IfStmt and short-circuit `||`.
//    Loop terminators are not classified.
//  * Short-circuit `&&` operand as a guard (`if (foo && !IsClosed()) { Disabled(); }`).
//    Marking `&&` would require per-operand analysis of which truth path
//    reaches which arm. Not used in the engine.
//  * Indirect guards through a local boolean variable
//    (`bool b = IsClosed(); if (!b) { Disabled(); }`).
// If any of these become real, add coverage here and extend ComputeOpenOnlyBlocks accordingly.

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] bool Disabled();
void OtherWork();

// (A) if (IsClosed()) return; rest.
[[clang::autortfm(autortfm_mode_enable)]] void A()
{
    if (AutoRTFM::IsClosed()) return;
    Disabled();
}

// (B) if (!IsClosed()) { disabled; }
[[clang::autortfm(autortfm_mode_enable)]] void B()
{
    if (!AutoRTFM::IsClosed())
    {
        Disabled();
    }
}

// (C) if (IsClosed()) {...} else { disabled; }
[[clang::autortfm(autortfm_mode_enable)]] void C()
{
    if (AutoRTFM::IsClosed())
    {
        OtherWork();
    }
    else
    {
        Disabled();
    }
}

// (D) UnreachableIfClosed at top, then plain call.
[[clang::autortfm(autortfm_mode_enable)]] void D()
{
    AutoRTFM::UnreachableIfClosed();
    Disabled();
}

// (E) UnreachableIfClosed at top, followed by an if-return and more.
[[clang::autortfm(autortfm_mode_enable)]] void E(bool cond)
{
    AutoRTFM::UnreachableIfClosed();
    if (cond) return;
    Disabled();
}

// (F) UnreachableIfClosed inside a then-arm guards code after it.
[[clang::autortfm(autortfm_mode_enable)]] void F(bool b)
{
    if (b)
    {
        AutoRTFM::UnreachableIfClosed();
        Disabled();
    }
}

// (G) UnreachableIfClosed at top, then a loop with a disabled call.
[[clang::autortfm(autortfm_mode_enable)]] void G(int n)
{
    AutoRTFM::UnreachableIfClosed();
    for (int i = 0; i < n; ++i)
    {
        Disabled();
    }
}

// (H) Short-circuit `||` with a guard on the LHS.
[[clang::autortfm(autortfm_mode_enable)]] void H(bool other)
{
    if (AutoRTFM::IsClosed() || other)
    {
        OtherWork();
    }
    else
    {
        Disabled();
    }
}

// (I) GetContextStatus() == on_track compare.
[[clang::autortfm(autortfm_mode_enable)]] void I()
{
    if (AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::OnTrack)
    {
        OtherWork();
    }
    else
    {
        Disabled();
    }
}

// (J) IsTransactional() guard - then-arm closed, else-arm open.
[[clang::autortfm(autortfm_mode_enable)]] void J()
{
    if (AutoRTFM::IsTransactional())
    {
        OtherWork();
    }
    else
    {
        Disabled();
    }
}

// (K) UnreachableIfClosed followed by a switch.
[[clang::autortfm(autortfm_mode_enable)]] void K(int x)
{
    AutoRTFM::UnreachableIfClosed();
    switch (x)
    {
        case 0: Disabled(); break;
        case 1: Disabled(); break;
        default: Disabled(); break;
    }
}

// (L) UnreachableIfClosed followed by short-circuit `&&` in an if-cond.
[[clang::autortfm(autortfm_mode_enable)]] void L(bool b)
{
    AutoRTFM::UnreachableIfClosed();
    if (b && Disabled())
    {
        Disabled();
    }
}

// (M) Pre-existing IsClosed guard inside a then-arm that gates the rest.
[[clang::autortfm(autortfm_mode_enable)]] void M(bool b)
{
    if (b)
    {
        if (AutoRTFM::IsClosed()) return;
        Disabled();
    }
}

// Force instantiation of everything
void Force(bool b, int n)
{
    A(); B(); C(); D(); E(b); F(b); G(n); H(b); I(); J(); K(n); L(b); M(b);
}
