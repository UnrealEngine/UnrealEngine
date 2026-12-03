// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/Declares.h"

#if CHAOS_DEBUG_DRAW
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/ChaosDebugDrawHandle.h"
#include "Chaos/ChaosDebugDrawInterface.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Math/Vector.h"

namespace ChaosDeformableTests
{
	/** Debug draw interface that records the drawn lines, spheres and points for tests to inspect instead of rendering them. */
	class FRecordingDebugDraw final : public Chaos::IDebugDrawInterface
	{
	public:
		struct FLine
		{
			FVector Start;
			FVector End;
		};

		struct FSphere
		{
			FVector Center;
			double Radius;
		};

		virtual void SetColor(const FLinearColor&) override {}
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
		virtual void DrawLine(const FVector& Start, const FVector& End) const override { Lines.Add({ Start, End }); }
		virtual void DrawText3d(const FString&, const FVector&) const override {}
		virtual void DrawBox(const FVector&, const FQuat&, const FVector&, double) const override {}
		virtual void DrawSphere(const FVector& Center, double Radius) const override { Spheres.Add({ Center, Radius }); }
		virtual void DrawCapsule(const FVector&, const double&, const double&, const FVector&, const FVector&, const FVector&) const override {}
		virtual void DrawMesh(const IDebugDrawMesh&) const override {}

		const TArray<FLine>& GetLines() const { return Lines; }
		const TArray<FVector>& GetPoints() const { return Points; }

		/** Drawn spheres, plus the spheres of drawn wire arcs: arcs are chains of connected lines on a great circle, fitted through their first, middle and last points. */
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
					const FVector B = Lines[ChainStart + NumSegments / 2].Start;
					const FVector C = Lines[Index - 1].End;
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
		mutable TArray<FLine> Lines;
		mutable TArray<FSphere> Spheres;
		mutable TArray<FVector> Points;
	};

	/** Runs the solver debug draw with only the given mode enabled and returns what it drew. */
	inline FRecordingDebugDraw RecordDebugDraw(FDeformableSolverTestScene& Scene, EDeformableDebugDraw Mode, const FUnifiedDeformableDebugDrawParams& Params = FUnifiedDeformableDebugDrawParams())
	{
		FRecordingDebugDraw Recorder;
		TBitArray<> EnabledModes(false, (int32)Mode + 1);
		EnabledModes[(int32)Mode] = true;
		Scene.GameThreadAccess().DebugDraw(EnabledModes, Chaos::FDebugDrawHandle(Recorder), Params);
		return Recorder;
	}
}
#endif // CHAOS_DEBUG_DRAW
