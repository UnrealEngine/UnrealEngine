// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestNestedNamedTupleParameters.h"
#include "Containers/VersePath.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "VerseVM/VVMVerseClass.h"

#include "VerseTestScriptCore.TestNestedNamedTupleParameters.gen.ipp"
#include "VerseTestScriptCmd.TestNestedNamedTupleParameters.sum_class.gen.ipp"

namespace verse {

int64 TestNestedNamedTupleParameters::SquareSelf(int64 A) { return A * A; }

int64 TestNestedNamedTupleParameters::SumTwo(TOptional<int64> const& X, TOptional<int64> const& Y)
{
    const int64 XVal = X.IsSet() ? X.GetValue() : 1;
    const int64 YVal = Y.IsSet() ? Y.GetValue() : 1;
    return XVal + YVal;
}

int64 TestNestedNamedTupleParameters::SumThree(int64 U, TOptional<int64> const& X, TOptional<int64> const& Y)
{
    const int64 XVal = X.IsSet() ? X.GetValue() : 1;
    const int64 YVal = Y.IsSet() ? Y.GetValue() : 1;
    return U + XVal + YVal;
}

int64 TestNestedNamedTupleParameters::SumFour(int64 A, int64 X, int64 Y, int64 Z) { return A + X + Y + Z; }

int64 TestNestedNamedTupleParameters::SumFourNamed(int64 A, int64 X, int64 Y, TOptional<int64> const& Z)
{
    const int64 ZVal = Z.IsSet() ? Z.GetValue() : 0;
    return A + X + Y + ZVal;
}

int64 TestNestedNamedTupleParameters::SumFourArray(int64 A,
                                                   TArray<int64> const& U,
                                                   TOptional<int64> const& X,
                                                   TOptional<int64> const& Y)
{
    const int64 XVal = X.IsSet() ? X.GetValue() : 1;
    const int64 YVal = Y.IsSet() ? Y.GetValue() : 1;
    if (U.Num())
    {
        return U[0] + XVal + YVal;
    }
    return XVal + YVal;
}

int64 sum_class::AddThreeMethod(TOptional<int64> const& X, TOptional<int64> const& Y) // const
{
    const int64 XVal = X.IsSet() ? X.GetValue() : 1;
    const int64 YVal = Y.IsSet() ? Y.GetValue() : 1;
    return Const1 + XVal + YVal;
}

int64 TestNestedNamedTupleParameters::SumFourFlat(int64 A, int64 X, int64 Y, int64 Z) { return A + X + Y + Z; }

int64 TestNestedNamedTupleParameters::SumTwoTuple(const verse::tuple<int64, int64>& X)
{
    return X.Get<0>() + X.Get<1>();
}

}
