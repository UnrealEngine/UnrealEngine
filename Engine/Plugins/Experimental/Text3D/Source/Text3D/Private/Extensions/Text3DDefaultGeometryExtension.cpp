// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultGeometryExtension.h"

#include "Text3DComponent.h"
#include "Subsystems/Text3DEngineSubsystem.h"

void UText3DDefaultGeometryExtension::SetUseOutline(const bool bValue)
{
	if (bUseOutline == bValue)
	{
		return;
	}

	bUseOutline = bValue;
	OnGeometryOptionsChanged();
}

void UText3DDefaultGeometryExtension::SetOutline(const float Value)
{
	if (FMath::IsNearlyEqual(Outline, Value))
	{
		return;
	}

	Outline = Value;
	OnGeometryOptionsChanged();
}

void UText3DDefaultGeometryExtension::SetExtrude(const float Value)
{
	const float NewValue = FMath::Max(0.0f, Value);
	if (FMath::IsNearlyEqual(Extrude, NewValue))
	{
		return;
	}

	Extrude = NewValue;
	OnGeometryOptionsChanged();
}

void UText3DDefaultGeometryExtension::SetBevel(const float Value)
{
	const float NewValue = FMath::Clamp(Value, 0.f, GetMaxBevel());
	if (FMath::IsNearlyEqual(Bevel, NewValue))
	{
		return;
	}
	
	Bevel = NewValue;
	OnGeometryOptionsChanged();
}

void UText3DDefaultGeometryExtension::SetBevelType(const EText3DBevelType Value)
{
	if (BevelType == Value)
	{
		return;
	}

	BevelType = Value;
	OnGeometryOptionsChanged();
}

void UText3DDefaultGeometryExtension::SetBevelSegments(const int32 Value)
{
	int32 MinBevelSegments = 1;
	if (BevelType == EText3DBevelType::HalfCircle)
	{
		MinBevelSegments = 2;
	}

	const int32 NewValue = FMath::Clamp(Value, MinBevelSegments, 15);
	if (BevelSegments == NewValue)
	{
		return;
	}
	
	BevelSegments = NewValue;
	OnGeometryOptionsChanged();
}

#if WITH_EDITOR
void UText3DDefaultGeometryExtension::PostEditChangeProperty(FPropertyChangedEvent& InEvent)
{
	Super::PostEditChangeProperty(InEvent);

	static const TSet<FName> PropertyNames =
	{
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, Extrude),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, Bevel),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, BevelType),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, BevelSegments),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, bUseOutline),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultGeometryExtension, Outline),
	};

	if (PropertyNames.Contains(InEvent.GetMemberPropertyName()))
	{
		OnGeometryOptionsChanged();
	}
}
#endif

UStaticMesh* UText3DDefaultGeometryExtension::GetGlyphMesh(uint32 InGlyphIndex, const FFreeTypeFace* InFontFace) const
{
	check(!!CachedFontData)
	return CachedFontData->GetGlyphMesh(InGlyphIndex, GlyphMeshParameters, InFontFace);
}

EText3DExtensionResult UText3DDefaultGeometryExtension::PreRendererUpdate(EText3DRendererFlags InFlag)
{
	if (InFlag != EText3DRendererFlags::Geometry)
	{
		return EText3DExtensionResult::Active;
	}

	const UText3DComponent* TextComponent = GetText3DComponent();
	UText3DEngineSubsystem* Subsystem = UText3DEngineSubsystem::Get();
	const uint32 TypefaceIndex = TextComponent->GetTypeFaceIndex();
	CachedFontData = &Subsystem->GetCachedFontData(TextComponent->GetFont(), TypefaceIndex);
	GlyphMeshParameters = {GetExtrude(), GetBevel(), GetBevelType(), GetBevelSegments(), GetUseOutline(), GetOutline(), TypefaceIndex};

	// Keep to clean after
	return EText3DExtensionResult::Active;
}

EText3DExtensionResult UText3DDefaultGeometryExtension::PostRendererUpdate(EText3DRendererFlags InFlag)
{
	CachedFontData = nullptr;
	return EText3DExtensionResult::Finished;
}

void UText3DDefaultGeometryExtension::OnGeometryOptionsChanged()
{
	// Extrude

	Extrude = FMath::Max(0.0f, Extrude);

	// Bevels
	
	Bevel = FMath::Clamp(Bevel, 0.f, GetMaxBevel());

	int32 MaxBevelSegments = 1;
	int32 MinBevelSegments = 1;
	switch (BevelType)
	{
	case EText3DBevelType::Linear:
	case EText3DBevelType::OneStep:
	case EText3DBevelType::TwoSteps:
	case EText3DBevelType::Engraved:
		{
			MaxBevelSegments = 1;
			break;
		}
	case EText3DBevelType::Convex:
	case EText3DBevelType::Concave:
		{
			MaxBevelSegments = 8;
			break;
		}
	case EText3DBevelType::HalfCircle:
		{
			MaxBevelSegments = 16;
			MinBevelSegments = 2;
			break;
		}
	}

	BevelSegments = FMath::Clamp(BevelSegments, MinBevelSegments, MaxBevelSegments);
	RequestUpdate(EText3DRendererFlags::All);
}

float UText3DDefaultGeometryExtension::GetMaxBevel() const
{
	return Extrude / 2.0f;
}
