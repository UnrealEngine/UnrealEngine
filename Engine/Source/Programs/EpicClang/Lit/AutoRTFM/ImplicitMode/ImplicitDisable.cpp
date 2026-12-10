// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s

#include "AutoRTFM.h"

template<autortfm_mode ExpectedMode, typename FnType>
void CheckTemplatedParameter(AUTORTFM_IMPLICIT_DISABLE FnType&& Fn)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Fn()) == ExpectedMode);
}
auto CheckLambdaAutoParameterIsEnabled = [](AUTORTFM_IMPLICIT_DISABLE auto Lambda)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Lambda()) == autortfm_mode_enable);
};
auto CheckLambdaAutoParameterIsDisabled = [](AUTORTFM_IMPLICIT_DISABLE auto Lambda)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Lambda()) == autortfm_mode_disable);
};
auto CheckLambdaAutoParameterIsOpened = [](AUTORTFM_IMPLICIT_DISABLE auto Lambda)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Lambda()) == autortfm_mode_open);
};
auto CheckLambdaAutoParameterIsOpenedNoSanitize = [](AUTORTFM_IMPLICIT_DISABLE auto Lambda)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Lambda()) == autortfm_mode_open);
};
auto CheckLambdaAutoParameterIsInferred = [](AUTORTFM_IMPLICIT_DISABLE auto Lambda)
{
    static_assert(AUTORTFM_MODE_OF_CALL(Lambda()) == autortfm_mode_enable);
};

void FunctionDefault()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_enable>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsEnabled(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}

AUTORTFM_ENABLE void FunctionEnabled()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_enable>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsEnabled(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}

AUTORTFM_DISABLE void FunctionDisabled()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsDisabled(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}

AUTORTFM_OPEN void FunctionOpened()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_open>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsOpened(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}

AUTORTFM_OPEN_NO_VALIDATION void FunctionOpenedNoValidation()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_open>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}

AUTORTFM_INFER void FunctionInferred()
{
    CheckTemplatedParameter<autortfm_mode_disable>([]{});
    CheckTemplatedParameter<autortfm_mode_disable>([] AUTORTFM_DISABLE {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN {});
    CheckTemplatedParameter<autortfm_mode_open>([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckTemplatedParameter<autortfm_mode_enable>([] AUTORTFM_INFER {});

    CheckLambdaAutoParameterIsDisabled([]{});
    CheckLambdaAutoParameterIsDisabled([] AUTORTFM_DISABLE {});
    CheckLambdaAutoParameterIsOpened([] AUTORTFM_OPEN {});
    CheckLambdaAutoParameterIsOpenedNoSanitize([] AUTORTFM_OPEN_NO_VALIDATION {});
    CheckLambdaAutoParameterIsInferred([] AUTORTFM_INFER {});

    auto LambdaDefault = []{};
    auto LambdaDisabled = [] AUTORTFM_DISABLE {};
    auto LambdaOpened = [] AUTORTFM_OPEN {};
    auto LambdaOpenedNoValidation = [] AUTORTFM_OPEN_NO_VALIDATION {};
    auto LambdaInferred = [] AUTORTFM_INFER {};

    CheckTemplatedParameter<autortfm_mode_enable>(LambdaDefault);
    CheckTemplatedParameter<autortfm_mode_disable>(LambdaDisabled);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpened);
    CheckTemplatedParameter<autortfm_mode_open>(LambdaOpenedNoValidation);
    CheckTemplatedParameter<autortfm_mode_enable>(LambdaInferred);

    CheckLambdaAutoParameterIsInferred(LambdaDefault);
    CheckLambdaAutoParameterIsDisabled(LambdaDisabled);
    CheckLambdaAutoParameterIsOpened(LambdaOpened);
    CheckLambdaAutoParameterIsOpenedNoSanitize(LambdaOpenedNoValidation);
    CheckLambdaAutoParameterIsInferred(LambdaInferred);
}
