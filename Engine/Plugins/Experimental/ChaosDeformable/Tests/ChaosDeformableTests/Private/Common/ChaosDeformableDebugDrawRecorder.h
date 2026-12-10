// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Solver debug draw recorder and draw matching helpers. Depends on the ChaosDeformable module only (no test fixture), so editor
// automation tests outside this module can include it too.

#include "Chaos/Declares.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawHandle.h"
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

namespace ChaosDeformableTests
{
	// Drawn positions are matched to solver positions by identity, in cm at the test scene coordinates
	constexpr double DebugDrawTolerance = 1.e-2;
	constexpr double DebugDrawAngleTolerance = 1.e-3;  // Radians
	constexpr double DebugDrawRatioTolerance = 1.e-3;

	/** Debug draw interface that records the drawn lines, spheres, points and texts for tests to inspect instead of rendering them. */
	class FRecordingDebugDraw final : public Chaos::IDebugDrawInterface
	{
	public:
		struct FLine
		{
			FVector Start;
			FVector End;
			FLinearColor Color;
		};

		struct FSphere
		{
			FVector Center;
			double Radius;
		};

		struct FText
		{
			FString Text;
			FVector Position;
		};

		virtual void SetColor(const FLinearColor& InColor) override { Color = InColor; }
		virtual void SetPointSize(float) override {}
		virtual void SetLineWidth(double) override {}
		virtual void SetWireframe(bool) override {}
		virtual void SetShaded(bool) override {}
		virtual void SetTranslucent(bool) override {}
		virtual void SetForegroundPriority() override {}
		virtual void SetWorldPriority() override {}
		virtual void ResetAllState() override {}
		virtual void ReservePoints(int32) override {}

		virtual void DrawPoint(const FVector& Position) const override { Points.Add(Position); }
		virtual void DrawLine(const FVector& Start, const FVector& End) const override { Lines.Add({ Start, End, Color }); }
		virtual void DrawText3d(const FString& Text, const FVector& Position) const override { Texts.Add({ Text, Position }); }
		virtual void DrawBox(const FVector&, const FQuat&, const FVector&, double) const override {}
		virtual void DrawSphere(const FVector& Center, double Radius) const override { Spheres.Add({ Center, Radius }); }
		virtual void DrawCapsule(const FVector&, const double&, const double&, const FVector&, const FVector&, const FVector&) const override {}
		virtual void DrawMesh(const IDebugDrawMesh&) const override { ++NumMeshes; }

		const TArray<FLine>& GetLines() const { return Lines; }
		const TArray<FVector>& GetPoints() const { return Points; }
		const TArray<FText>& GetTexts() const { return Texts; }
		int32 GetNumPrimitives() const { return Lines.Num() + Points.Num() + Texts.Num() + Spheres.Num() + NumMeshes; }

		/**
		 * Drawn spheres, plus the spheres of drawn wire arcs and circles: chains of connected lines on a great circle,
		 * fitted through three of their points (closed circles end where they start, so they use points a third apart).
		 */
		TArray<FSphere> GetSpheres() const
		{
			TArray<FSphere> Result = Spheres;
			int32 ChainStart = 0;
			for (int32 Index = 1; Index <= Lines.Num(); ++Index)
			{
				if (Index < Lines.Num() && Lines[Index].Start == Lines[Index - 1].End)
				{
					continue;
				}
				const int32 NumSegments = Index - ChainStart;
				if (NumSegments >= 2)
				{
					const FVector A = Lines[ChainStart].Start;
					FVector B = Lines[ChainStart + NumSegments / 2].Start;
					FVector C = Lines[Index - 1].End;
					if (NumSegments >= 3 && (C - A).SizeSquared() < 1.e-6 * (B - A).SizeSquared())
					{
						B = Lines[ChainStart + NumSegments / 3].Start;
						C = Lines[ChainStart + 2 * NumSegments / 3].Start;
					}
					const FVector CA = A - C;
					const FVector CB = B - C;
					const FVector PlaneNormal = FVector::CrossProduct(CA, CB);
					const double PlaneNormalSizeSquared = PlaneNormal.SizeSquared();
					if (PlaneNormalSizeSquared > UE_DOUBLE_SMALL_NUMBER)
					{
						const FVector Center = C + FVector::CrossProduct(CA.SizeSquared() * CB - CB.SizeSquared() * CA, PlaneNormal) / (2. * PlaneNormalSizeSquared);
						Result.Add({ Center, (A - Center).Size() });
					}
				}
				ChainStart = Index;
			}
			return Result;
		}

	private:
		FLinearColor Color = FLinearColor::White;
		mutable TArray<FLine> Lines;
		mutable TArray<FSphere> Spheres;
		mutable TArray<FVector> Points;
		mutable TArray<FText> Texts;
		mutable int32 NumMeshes = 0;
	};

	inline TBitArray<> MakeDebugDrawModes(EDeformableDebugDraw Mode)
	{
		TBitArray<> EnabledModes(false, (int32)Mode + 1);
		EnabledModes[(int32)Mode] = true;
		return EnabledModes;
	}

	/** Runs the solver debug draw with only the given mode enabled and returns what it drew. */
	inline FRecordingDebugDraw RecordSolverDebugDraw(const Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess& Solver, EDeformableDebugDraw Mode, const FUnifiedDeformableDebugDrawParams& Params = FUnifiedDeformableDebugDrawParams())
	{
		FRecordingDebugDraw Recorder;
		Solver.DebugDraw(MakeDebugDrawModes(Mode), Chaos::FDebugDrawHandle(Recorder), Params);
		return Recorder;
	}

	/** Index of the drawn line starting at the given world position, or INDEX_NONE. */
	inline int32 FindDrawnLineStartingAt(const FRecordingDebugDraw& Draw, const FVector& Start, double Tolerance)
	{
		const TArray<FRecordingDebugDraw::FLine>& Lines = Draw.GetLines();
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			if ((Lines[Index].Start - Start).Size() < Tolerance)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	/** Index of the position whose world location is the given drawn point, or INDEX_NONE. */
	inline int32 FindDrawnPosition(TConstArrayView<Chaos::Softs::FSolverVec3> Positions, const FDeformableDebugDrawParams& Params, const FVector& DrawnPoint, double Tolerance)
	{
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			if ((DeformableDebugDraw::GetWorldPosition(Params, Positions[Index]) - DrawnPoint).Size() < Tolerance)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	inline double GetAngleBetween(const FVector& A, const FVector& B)
	{
		return FMath::Atan2(FVector::CrossProduct(A, B).Size(), FVector::DotProduct(A, B));
	}

	/** Worst angle and spread of the length ratios between drawn arrows and the measured vectors they claim to show. */
	struct FDrawnVectorComparison
	{
		double MaxAngle = 0.;
		double MinRatio = TNumericLimits<double>::Max();
		double MaxRatio = 0.;

		double GetRatioSpread() const { return MaxRatio > 0. ? (MaxRatio - MinRatio) / MaxRatio : 0.; }
	};

	inline FDrawnVectorComparison CompareDrawnVectors(TConstArrayView<FVector> Drawn, TConstArrayView<FVector> Measured)
	{
		check(Drawn.Num() == Measured.Num());
		FDrawnVectorComparison Result;
		for (int32 Index = 0; Index < Drawn.Num(); ++Index)
		{
			Result.MaxAngle = FMath::Max(Result.MaxAngle, GetAngleBetween(Drawn[Index], Measured[Index]));
			const double Ratio = Drawn[Index].Size() / FMath::Max(Measured[Index].Size(), UE_DOUBLE_SMALL_NUMBER);
			Result.MinRatio = FMath::Min(Result.MinRatio, Ratio);
			Result.MaxRatio = FMath::Max(Result.MaxRatio, Ratio);
		}
		return Result;
	}

	/** Solver debug draw params carrying the solver local space, as FUnifiedDeformableSolver::DebugDraw sets them. */
	inline FUnifiedDeformableDebugDrawParams MakeWorldDebugDrawParams(const Chaos::Softs::FUnifiedDeformableSolver& Solver)
	{
		FUnifiedDeformableDebugDrawParams Params;
		Params.LocalSpaceScale = (float)Solver.GetLocalSpaceScale();
		Params.LocalSpaceLocation = FVector(Solver.GetLocalSpaceLocation());
		return Params;
	}
}
#endif // CHAOS_DEBUG_DRAW
