// Copyright Epic Games, Inc. All Rights Reserved.


#include "NiagaraEditorPreviewActor.h"

#include "NiagaraComponent.h"
#include "NiagaraSystemInstanceController.h"

#include "UObject/ConstructorHelpers.h"
#include "Components/ArrowComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditorPreviewActor)

namespace NiagaraEditorPreviewActorPrivate
{
	TOptional<FVector> InterpolatePoints(float ShapeU, TConstArrayView<FVector> ShapePoints, ENiagaraEditorPreviewActorPlaybackType PlaybackType, double Tension)
	{
		const int32 NumPoints = ShapePoints.Num();
		if (NumPoints == 0)
		{
			return {};
		}

		const int32 NumPointsMinusOne = ShapePoints.Num() - 1;

		FVector Points[4];
		double Interp = 0.0f;
		{
			switch (PlaybackType)
			{
				default:
				case ENiagaraEditorPreviewActorPlaybackType::Once:
				{
					const double PointU = ShapeU * double(NumPointsMinusOne);
					const int32 Point = FMath::FloorToInt(PointU);
					Points[0] = ShapePoints[FMath::Clamp(Point - 1, 0, NumPointsMinusOne)];
					Points[1] = ShapePoints[FMath::Clamp(Point    , 0, NumPointsMinusOne)];
					Points[2] = ShapePoints[FMath::Clamp(Point + 1, 0, NumPointsMinusOne)];
					Points[3] = ShapePoints[FMath::Clamp(Point + 2, 0, NumPointsMinusOne)];
					Interp = FMath::Fractional(PointU);
					break;
				}
				case ENiagaraEditorPreviewActorPlaybackType::Looping:
				{
					const double PointU = ShapeU * double(NumPoints);
					const int32 Point = FMath::FloorToInt(PointU) + NumPoints;
					Points[0] = ShapePoints[FMath::Modulo(Point - 1, NumPoints)];
					Points[1] = ShapePoints[FMath::Modulo(Point    , NumPoints)];
					Points[2] = ShapePoints[FMath::Modulo(Point + 1, NumPoints)];
					Points[3] = ShapePoints[FMath::Modulo(Point + 2, NumPoints)];
					Interp = FMath::Fractional(PointU);
					break;
				}
				case ENiagaraEditorPreviewActorPlaybackType::PingPong:
				{
					const double PointU = ShapeU * double(NumPointsMinusOne);
					const int32 Point = FMath::FloorToInt(PointU);
					Points[0] = ShapePoints[FMath::Abs(FMath::Modulo(Point - 1, NumPoints))];
					Points[1] = ShapePoints[FMath::Abs(FMath::Modulo(Point    , NumPoints))];
					Points[2] = ShapePoints[FMath::Abs(FMath::Modulo(Point + 1, NumPoints))];
					Points[3] = ShapePoints[FMath::Abs(FMath::Modulo(Point + 2, NumPoints))];
					Interp = FMath::Fractional(PointU);
					break;
				}
			}
		}

		const double T = FMath::Fractional(Interp);
		const double T2 = T * T;
		const double T3 = T2 * T;
		const double C1 =  2.0 * T3 - 3.0 * T2 + 1.0;
		const double C2 = -2.0 * T3 + 3.0 * T2;
		const double C3 = T3 - 2.0 * T2 + T;
		const double C4 = T3 - T2;

		FVector Temp;
		Temp  = (C1 * Points[1]) + (C2 * Points[2]);
		Temp += Tension * C3 * (Points[2] - Points[0]);
		Temp += Tension * C4 * (Points[3] - Points[1]);
		return Temp * 0.5;
	}
}

ANiagaraEditorPreviewActor::ANiagaraEditorPreviewActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ArrowComponent = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("ArrowComponent0"));
	RootComponent = ArrowComponent;

	NiagaraComponent = CreateDefaultSubobject<UNiagaraComponent>(TEXT("NiagaraComponent0"));
	NiagaraComponent->SetupAttachment(ArrowComponent);
	NiagaraComponent->SetAllowScalability(false);

	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	bIsEditorOnlyActor = true;

	CustomShapePoints.Emplace(-200.0f, 0.0f, 0.0f);
	CustomShapePoints.Emplace( 200.0f, 0.0f, 0.0f);
}

void ANiagaraEditorPreviewActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

	//if (NiagaraComponent)
	//{
	//	NiagaraComponent->OnSystemFinished.AddUniqueDynamic(this, &ANiagaraActor::OnNiagaraSystemFinished);
	//}
}

void ANiagaraEditorPreviewActor::PostUnregisterAllComponents()
{
	Super::PostUnregisterAllComponents();

	//// Clear Notification Delegate
	//if (NiagaraComponent)
	//{
	//	NiagaraComponent->OnSystemFinished.RemoveAll(this);
	//}
}

void ANiagaraEditorPreviewActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	if ( NiagaraComponent->IsActive() == false )
	{
		NiagaraComponent->Activate();
	}

	FNiagaraSystemInstanceControllerConstPtr SystemInstanceController = NiagaraComponent->GetSystemInstanceController();
	if (SystemInstanceController == nullptr)
	{
		return;
	}

	const float CurrentTime = SystemInstanceController->GetAge();
	float MotionTime = CurrentTime / MotionDuration;

	switch (PlaybackType)
	{
		case ENiagaraEditorPreviewActorPlaybackType::Once:
			MotionTime = FMath::Clamp(MotionTime, 0.0f, 1.0f);
			break;
		case ENiagaraEditorPreviewActorPlaybackType::Looping:
			MotionTime = FMath::Fractional(MotionTime);
			break;
		case ENiagaraEditorPreviewActorPlaybackType::PingPong:
			MotionTime = ((FMath::FloorToInt(MotionTime) & 1) == 0) ? FMath::Fractional(MotionTime) : 1.0f - FMath::Fractional(MotionTime);
			break;
	}

	TOptional<FVector> NewLocation;
	switch (MotionType)
	{
		case ENiagaraEditorPreviewActorShapeType::Square:
		{
			const FVector2D HSize = SquareSize * 0.5;
			const FVector Points[] =
			{
				FVector(-HSize.X, -HSize.Y, 0.0),
				FVector( HSize.X, -HSize.Y, 0.0),
				FVector( HSize.X,  HSize.Y, 0.0),
				FVector(-HSize.X,  HSize.Y, 0.0),
			};
			NewLocation = NiagaraEditorPreviewActorPrivate::InterpolatePoints(MotionTime, Points, PlaybackType, ShapeTension);
			break;
		}

		case ENiagaraEditorPreviewActorShapeType::Triangle:
		{
			const FVector2D HSize = TriangleSize * 0.5;
			const FVector Points[] =
			{
				FVector(     0.0, -HSize.Y, 0.0),
				FVector( HSize.X,  HSize.Y, 0.0),
				FVector(-HSize.X,  HSize.Y, 0.0),
			};
			NewLocation = NiagaraEditorPreviewActorPrivate::InterpolatePoints(MotionTime, Points, PlaybackType, ShapeTension);
			break;
		}

		case ENiagaraEditorPreviewActorShapeType::Circle:
		{
			const double R = CircleRotationRate.Get(1.0);
			const double S = FMath::Sin(MotionTime * R * UE_TWO_PI);
			const double C = FMath::Cos(MotionTime * R * UE_TWO_PI);

			const double Radius = FMath::Lerp(CircleRadius, CircleEndRadius.Get(CircleRadius), MotionTime);
			NewLocation = FVector(S, C, 0.0) * Radius;
			break;
		}

		case ENiagaraEditorPreviewActorShapeType::Custom:
		{
			NewLocation = NiagaraEditorPreviewActorPrivate::InterpolatePoints(MotionTime, CustomShapePoints, PlaybackType, ShapeTension);
			break;
		}

		case ENiagaraEditorPreviewActorShapeType::Blueprint:
		{
			FVector TempLocation = FVector::ZeroVector;
			CalculateLocation(MotionTime, TempLocation);
			NewLocation = TempLocation;
			break;
		}
	}

	if (NewLocation.IsSet())
	{
		const FVector L = ShapeRotation.RotateVector(NewLocation.GetValue()) * ShapeScale;
		NiagaraComponent->SetRelativeLocation(L);
	}
}

#if WITH_EDITOR
bool ANiagaraEditorPreviewActor::GetReferencedContentObjects(TArray<UObject*>& Objects) const
{
	Super::GetReferencedContentObjects(Objects);

	if (UNiagaraSystem* System = NiagaraComponent->GetAsset())
	{
		Objects.Add(System);
	}

	return true;
}
#endif // WITH_EDITOR

