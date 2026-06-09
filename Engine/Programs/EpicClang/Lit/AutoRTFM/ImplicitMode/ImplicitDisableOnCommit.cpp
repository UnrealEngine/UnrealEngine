// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s

#include "AutoRTFM.h"

[[clang::autortfm(autortfm_mode_disable)]] void Disabled();

struct Struct
{
    [[clang::autortfm(autortfm_mode_enable)]] void Enabled()
    {
        AutoRTFM::OnCommit([this]
        {
            Disabled();
        });
    }
};

void Caller()
{
    Struct s;
    s.Enabled();
}
