// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Math/UnrealMathUtility.h"
#include "VerseBenchmarkNative.gen.h"
#include "VerseBenchmarkNative.gen.ipp"

namespace verse {
namespace {
struct FNBody
{
    double X;
    double Y;
    double Z;
    double VX;
    double VY;
    double VZ;
    double Mass;
};

bool InitializeNBodySystem(
    const TArray<double>& InitialBodies,
    int64 BodyCount,
    int64 BodyFieldCount,
    TArray<FNBody>& Bodies)
{
    if (BodyCount <= 0 || BodyFieldCount < 7 || BodyCount > InitialBodies.Num() ||
        BodyFieldCount > InitialBodies.Num() || BodyCount * BodyFieldCount != InitialBodies.Num())
    {
        return false;
    }

    const int32 NativeBodyCount = IntCastChecked<int32>(BodyCount);
    const int32 NativeBodyFieldCount = IntCastChecked<int32>(BodyFieldCount);
    Bodies.SetNumUninitialized(NativeBodyCount);
    for (int32 I = 0; I < NativeBodyCount; ++I)
    {
        const int32 Offset = I * NativeBodyFieldCount;
        Bodies[I] = {
            InitialBodies[Offset],
            InitialBodies[Offset + 1],
            InitialBodies[Offset + 2],
            InitialBodies[Offset + 3],
            InitialBodies[Offset + 4],
            InitialBodies[Offset + 5],
            InitialBodies[Offset + 6],
        };
    }

    double PX = 0.0;
    double PY = 0.0;
    double PZ = 0.0;
    for (const FNBody& Body : Bodies)
    {
        PX += Body.VX * Body.Mass;
        PY += Body.VY * Body.Mass;
        PZ += Body.VZ * Body.Mass;
    }

    const double SolarMass = Bodies[0].Mass;
    if (SolarMass == 0.0)
    {
        return false;
    }
    Bodies[0].VX = -PX / SolarMass;
    Bodies[0].VY = -PY / SolarMass;
    Bodies[0].VZ = -PZ / SolarMass;
    return true;
}

void AdvanceNBodySystem(TArray<FNBody>& Bodies, double DT)
{
    for (int32 I = 0; I < Bodies.Num(); ++I)
    {
        FNBody& BodyI = Bodies[I];
        for (int32 J = I + 1; J < Bodies.Num(); ++J)
        {
            FNBody& BodyJ = Bodies[J];
            const double DX = BodyI.X - BodyJ.X;
            const double DY = BodyI.Y - BodyJ.Y;
            const double DZ = BodyI.Z - BodyJ.Z;
            const double Distance = FMath::Sqrt(DX * DX + DY * DY + DZ * DZ);
            const double Magnitude = DT / (Distance * Distance * Distance);

            BodyI.VX -= DX * BodyJ.Mass * Magnitude;
            BodyI.VY -= DY * BodyJ.Mass * Magnitude;
            BodyI.VZ -= DZ * BodyJ.Mass * Magnitude;

            BodyJ.VX += DX * BodyI.Mass * Magnitude;
            BodyJ.VY += DY * BodyI.Mass * Magnitude;
            BodyJ.VZ += DZ * BodyI.Mass * Magnitude;
        }
    }

    for (FNBody& Body : Bodies)
    {
        Body.X += DT * Body.VX;
        Body.Y += DT * Body.VY;
        Body.Z += DT * Body.VZ;
    }
}

double CalculateNBodyEnergy(const TArray<FNBody>& Bodies)
{
    double Energy = 0.0;
    for (int32 I = 0; I < Bodies.Num(); ++I)
    {
        const FNBody& BodyI = Bodies[I];
        Energy += 0.5 * BodyI.Mass *
            (BodyI.VX * BodyI.VX + BodyI.VY * BodyI.VY + BodyI.VZ * BodyI.VZ);

        for (int32 J = I + 1; J < Bodies.Num(); ++J)
        {
            const FNBody& BodyJ = Bodies[J];
            const double DX = BodyI.X - BodyJ.X;
            const double DY = BodyI.Y - BodyJ.Y;
            const double DZ = BodyI.Z - BodyJ.Z;
            const double Distance = FMath::Sqrt(DX * DX + DY * DY + DZ * DZ);
            Energy -= (BodyI.Mass * BodyJ.Mass) / Distance;
        }
    }
    return Energy;
}
} // namespace

void Benchmarks::AdvanceNBodyPair(
    TVerseFunction<void(double, double, double)> UpdateI,
    TVerseFunction<void(double, double, double)> UpdateJ,
    double IX,
    double IY,
    double IZ,
    double IVX,
    double IVY,
    double IVZ,
    double IMass,
    double JX,
    double JY,
    double JZ,
    double JVX,
    double JVY,
    double JVZ,
    double JMass,
    double DT)
{
    const double DX = IX - JX;
    const double DY = IY - JY;
    const double DZ = IZ - JZ;
    const double Distance = FMath::Sqrt(DX * DX + DY * DY + DZ * DZ);
    const double Magnitude = DT / (Distance * Distance * Distance);

    const double NewIVX = IVX - DX * JMass * Magnitude;
    const double NewIVY = IVY - DY * JMass * Magnitude;
    const double NewIVZ = IVZ - DZ * JMass * Magnitude;
    const double NewJVX = JVX + DX * IMass * Magnitude;
    const double NewJVY = JVY + DY * IMass * Magnitude;
    const double NewJVZ = JVZ + DZ * IMass * Magnitude;

    const FExecutionContext& ExecutionContext = FExecutionContext::GetActiveContext();
    UpdateI(ExecutionContext, NewIVX, NewIVY, NewIVZ);
    UpdateJ(ExecutionContext, NewJVX, NewJVY, NewJVZ);
}

TOptional<double> Benchmarks::RunNBodyBenchmark(
    const TArray<double>& InitialBodies,
    int64 BodyCount,
    int64 BodyFieldCount,
    int64 MaxN,
    int64 MaxMultiple)
{
    if (MaxN < 3 || MaxN > MAX_int32 || MaxMultiple <= 0 || MaxMultiple > MAX_int32)
    {
        return {};
    }

    double Result = 0.0;
    TArray<FNBody> Bodies;
    for (int64 N = 3; N <= MaxN; N *= 2)
    {
        if (!InitializeNBodySystem(InitialBodies, BodyCount, BodyFieldCount, Bodies))
        {
            return {};
        }

        Result += CalculateNBodyEnergy(Bodies);
        const int64 StepCount = N * MaxMultiple;
        for (int64 I = 0; I < StepCount; ++I)
        {
            AdvanceNBodySystem(Bodies, 0.01);
        }
        Result += CalculateNBodyEnergy(Bodies);

        if (N > MaxN / 2)
        {
            break;
        }
    }

    return Result;
}
} // namespace verse
