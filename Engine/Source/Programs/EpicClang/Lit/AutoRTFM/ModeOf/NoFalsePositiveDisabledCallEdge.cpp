// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s
// RUN: clang-cl %windows_options -fautortfm /Zs %s

// AUTORTFM_MODE_OF / AUTORTFM_MODE_OF_CALL are compile-time queries -
// they ask Clang for the resolved mode of the argument expression
// without actually invoking the call. They expand to
// __autortfm_get_mode(__autortfm_declcall(...)), which Clang folds
// during constant evaluation and never lowers to runtime code.
//
// Because of that, an AUTORTFM_MODE_OF_CALL nested inside an enabled
// function (or template, or lambda) must NOT contribute a call-graph
// edge to the enclosing function. Without this rule, asking for the
// mode of a disabled callee from enable context triggers
// `err_autortfm_call_disabled_from_enabled`, even though no call
// actually happens. The original report:
//
//     TypedElementQueryBuilder.inl:536: error: call to AutoRTFM-disabled
//     lambda 'operator()' from AutoRTFM-enabled lambda 'operator()<...>'
//       if constexpr (AUTORTFM_MODE_OF_CALL(Caller(...)) == autortfm_mode_disable)
//
// where `Caller` was a disabled functor and the surrounding template
// lambda was enabled.
//
// `-Werror -Wno-unused-value` ensures we don't accept the unused
// `static_assert` predicate expression as a warning.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledLeaf();
AUTORTFM_DISABLE void DisabledLeafWithArgs(int, const char*);

struct AUTORTFM_DISABLE DisabledFunctor
{
    void operator()(int) const;
};

// Regression: AUTORTFM_MODE_OF_CALL must not create a call-graph edge
// from an enabled function to a disabled callee. This function would
// previously fail with err_autortfm_call_disabled_from_enabled.
void EnabledFunction()
{
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledLeaf()) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledLeafWithArgs(1, "x")) == autortfm_mode_disable);
    static_assert(AUTORTFM_MODE_OF_CALL(DisabledFunctor{}(0)) == autortfm_mode_disable);
}

// Same shape inside an enabled template - covers the
// TypedElementQueryBuilder.inl reproducer (an `if constexpr` branching
// on the queried mode of a disabled callable, instantiated from an
// enabled context).
template <typename Fn, typename... Args>
void EnabledTemplate(Fn fn, Args... args)
{
    if constexpr (AUTORTFM_MODE_OF_CALL(fn(args...)) == autortfm_mode_disable)
    {
        // Note: we don't actually call fn() here, because that would
        // be a real disabled call. The point of the test is that the
        // mode-of-call query itself doesn't synthesise an edge.
    }
}

void ForceInstantiation()
{
    EnabledTemplate(DisabledFunctor{}, 0);
    EnabledTemplate(&DisabledLeafWithArgs, 1, "x");
}

// Same shape inside an enabled lambda.
void EnabledLambdaCaller()
{
    auto Lam = [](auto fn, auto... args)
    {
        if constexpr (AUTORTFM_MODE_OF_CALL(fn(args...)) == autortfm_mode_disable)
        {
        }
    };
    Lam(DisabledFunctor{}, 0);
    Lam(&DisabledLeafWithArgs, 1, "x");
}

// AUTORTFM_MODE_OF (without _CALL) must also not synthesise edges
// when it inspects a disabled function pointer.
void EnabledFunctionUsingModeOf()
{
    static_assert(AUTORTFM_MODE_OF(&DisabledLeaf) == autortfm_mode_disable);
}
