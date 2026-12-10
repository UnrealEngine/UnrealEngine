// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeScriptUtils.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Landscape.h"
#include "LandscapeEditLayer.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapePrivate.h"
#include "LandscapeProxy.h"
#include "Misc/App.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

namespace UE::Landscape
{

FString FScriptError::ToString() const
{
	if (IsArgError())
	{
		return FString::Printf(TEXT("[InvalidArgument:Arg] (%s) %s"), *ArgName, *Message);
	}

	return Message;
}

void RaiseScriptError(const FString& Message)
{
	if (FFrame::GetThreadLocalTopStackFrame() == nullptr)
	{
		UE_LOGF(LogLandscape, Error, "%ls", *Message);
		return;
	}
	UKismetSystemLibrary::RaiseScriptError(Message);
}

void RaiseScriptArgError(FStringView ArgName, const FString& Message)
{
	RaiseScriptError(FScriptError::ForArg(ArgName, Message).ToString());
}

#if WITH_EDITOR
FSuccessOrScriptError ValidateIsEditorWorld(const UObject* WorldContextObject)
{
	const UWorld* World = (WorldContextObject != nullptr) ? WorldContextObject->GetWorld() : nullptr;
	if ((World != nullptr) && (World->WorldType == EWorldType::Editor))
	{
		return MakeValue();
	}

	const AActor* Actor = Cast<AActor>(WorldContextObject);
	return FScriptError(FString::Printf(TEXT("'%s' is not in the editor world. PIE and preview worlds are not supported."),
		(Actor != nullptr) ? *Actor->GetActorNameOrLabel() : *GetNameSafe(WorldContextObject)));
}

FSuccessOrScriptError ValidateLandscapeArgIsEditable(const ALandscape* Landscape, FStringView ArgName)
{
	if (!IsValid(Landscape))
	{
		return FScriptError::ForArg(ArgName, TEXT("landscape is None or has been destroyed."));
	}

	if (FSuccessOrScriptError IsEditorWorld = ValidateIsEditorWorld(Landscape); IsEditorWorld.HasError())
	{
		return FScriptError::ForArg(ArgName, IsEditorWorld.GetError().Message);
	}

	// A landscape actor spawned directly has no edit layers until it is imported, and ALandscape's selection getter checks for one
	if (Landscape->GetEditLayersConst().IsEmpty())
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("landscape '%s' has no edit layers. It has not been initialized with landscape data."),
			*Landscape->GetActorNameOrLabel()));
	}

	return MakeValue();
}

TValueOrScriptError<ULandscapeInfo*> FindLandscapeInfo(const ALandscape& Landscape)
{
	ULandscapeInfo* LandscapeInfo = Landscape.GetLandscapeInfo();
	if (LandscapeInfo == nullptr)
	{
		return FScriptError(FString::Printf(TEXT("landscape '%s' has no landscape info; it has not been registered with the world."), *Landscape.GetActorNameOrLabel()));
	}

	return MakeValue(LandscapeInfo);
}

FSuccessOrScriptError ValidateLandscapeIsFullyLoaded(const ALandscape& Landscape, const TCHAR* Action)
{
	const TValueOrScriptError<ULandscapeInfo*> LandscapeInfo = FindLandscapeInfo(Landscape);
	if (LandscapeInfo.HasError())
	{
		return LandscapeInfo;
	}

	const FIntRect CompleteExtent = LandscapeInfo.GetValue()->GetCompleteLandscapeExtent();
	if (LandscapeInfo.GetValue()->HasUnloadedComponentsInRegion(CompleteExtent.Min.X, CompleteExtent.Min.Y, CompleteExtent.Max.X, CompleteExtent.Max.Y))
	{
		return FScriptError(FString::Printf(TEXT("landscape '%s' has unloaded streaming proxies. Load the whole landscape before %s."),
			*Landscape.GetActorNameOrLabel(), Action));
	}

	return MakeValue();
}

TValueOrScriptError<FIntRect> FindCompleteLandscapeExtent(const ALandscape& Landscape)
{
	const ULandscapeInfo* LandscapeInfo = Landscape.GetLandscapeInfo();
	// The complete extent is left inverted when the landscape has no component at all, loaded or not
	const FIntRect CompleteExtent = (LandscapeInfo != nullptr) ? LandscapeInfo->GetCompleteLandscapeExtent() : FIntRect(FIntPoint(1, 1), FIntPoint(0, 0));
	if ((CompleteExtent.Min.X > CompleteExtent.Max.X) || (CompleteExtent.Min.Y > CompleteExtent.Max.Y))
	{
		return FScriptError(FString::Printf(TEXT("landscape '%s' has no components."), *Landscape.GetActorNameOrLabel()));
	}

	return MakeValue(CompleteExtent);
}

FSuccessOrScriptError ValidateRegionArgIsLoaded(const ALandscape& Landscape, const FIntRect& Region, FStringView ArgName)
{
	const TValueOrScriptError<ULandscapeInfo*> LandscapeInfo = FindLandscapeInfo(Landscape);
	if (LandscapeInfo.HasError())
	{
		return LandscapeInfo;
	}

	const TValueOrScriptError<FIntRect> CompleteExtentResult = FindCompleteLandscapeExtent(Landscape);
	if (CompleteExtentResult.HasError())
	{
		return CompleteExtentResult;
	}

	const FIntRect& CompleteExtent = CompleteExtentResult.GetValue();
	const bool bIsInsideExtent = (Region.Min.X >= CompleteExtent.Min.X) && (Region.Min.Y >= CompleteExtent.Min.Y)
		&& (Region.Max.X <= CompleteExtent.Max.X) && (Region.Max.Y <= CompleteExtent.Max.Y);
	if ((Region.Min.X > Region.Max.X) || (Region.Min.Y > Region.Max.Y) || !bIsInsideExtent)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s, expected Min <= Max inside the extent of landscape '%s': %s"),
			*Region.ToString(), *Landscape.GetActorNameOrLabel(), *CompleteExtent.ToString()));
	}

	if (LandscapeInfo.GetValue()->HasUnloadedComponentsInRegion(Region.Min.X, Region.Min.Y, Region.Max.X, Region.Max.Y))
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("Value: %s touches unloaded streaming proxies of landscape '%s'. Load them first, or pass a region inside GetLoadedExtent()."),
			*Region.ToString(), *Landscape.GetActorNameOrLabel()));
	}

	return MakeValue();
}

FSuccessOrScriptError ValidateLandscapeMergedResultIsAvailable(const ALandscape& Landscape)
{
	if (!FApp::CanEverRender())
	{
		return FScriptError(FString::Printf(TEXT("landscape '%s' has no merged result without rendering (commandlet or -NullRHI). Use an edit layer instead."),
			*Landscape.GetActorNameOrLabel()));
	}

	return MakeValue();
}

TValueOrScriptError<const ULandscapeEditLayerBase*> FindEditLayer(const ALandscape& Landscape, FName EditLayerName, FStringView ArgName)
{
	const ULandscapeEditLayerBase* EditLayer = Landscape.GetEditLayerConst(EditLayerName);
	if (EditLayer == nullptr)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("landscape '%s' has no edit layer named '%s'. Call GetEditLayers() to list them."),
			*Landscape.GetActorNameOrLabel(), *EditLayerName.ToString()));
	}

	return MakeValue(EditLayer);
}

TValueOrScriptError<const ULandscapeEditLayerBase*> FindReadableEditLayer(const ALandscape& Landscape, FName EditLayerName, FStringView ArgName)
{
	TValueOrScriptError<const ULandscapeEditLayerBase*> EditLayer = FindEditLayer(Landscape, EditLayerName, ArgName);
	if (EditLayer.HasValue() && !EditLayer.GetValue()->NeedsPersistentTextures())
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("edit layer '%s' of type %s has no stored data; it is computed. Use the merged result instead."),
			*EditLayerName.ToString(), *EditLayer.GetValue()->GetClass()->GetName()));
	}

	return EditLayer;
}

TValueOrScriptError<const ULandscapeEditLayerBase*> FindWritableEditLayer(const ALandscape& Landscape, FName EditLayerName, FStringView ArgName)
{
	TValueOrScriptError<const ULandscapeEditLayerBase*> EditLayer = FindEditLayer(Landscape, EditLayerName, ArgName);
	if (EditLayer.HasValue() && !EditLayer.GetValue()->SupportsEditingTools())
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("edit layer '%s' of type %s is computed and can't be written. Write to a standard edit layer."),
			*EditLayerName.ToString(), *EditLayer.GetValue()->GetClass()->GetName()));
	}

	return EditLayer;
}

TValueOrScriptError<int32> FindEditLayerIndex(const ALandscape& Landscape, const ULandscapeEditLayerBase* EditLayer, FStringView ArgName)
{
	// Checked before the lookup : a layer whose edit layer object failed to load would match a null argument
	if (FSuccessOrScriptError NotNull = ValidateArgNotNull(EditLayer, ArgName); NotNull.HasError())
	{
		return NotNull;
	}

	const int32 EditLayerIndex = Landscape.GetLayerIndex(EditLayer);
	if (EditLayerIndex == INDEX_NONE)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("'%s' is not an edit layer of landscape '%s'. Call GetEditLayers() to list them."),
			*EditLayer->GetLayerName().ToString(), *Landscape.GetActorNameOrLabel()));
	}

	return MakeValue(EditLayerIndex);
}

TValueOrScriptError<const FLandscapeTargetLayerSettings*> FindTargetLayerSettings(const ALandscape& Landscape, FName TargetLayerName, FStringView ArgName)
{
	const FLandscapeTargetLayerSettings* TargetLayer = Landscape.GetTargetLayers().Find(TargetLayerName);
	if (TargetLayer == nullptr)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("landscape '%s' has no target layer named '%s'. Call GetTargetLayerNames() to list them."),
			*Landscape.GetActorNameOrLabel(), *TargetLayerName.ToString()));
	}

	return MakeValue(TargetLayer);
}

TValueOrScriptError<ULandscapeLayerInfoObject*> FindTargetLayerInfo(const ALandscape& Landscape, FName TargetLayerName, FStringView ArgName)
{
	const TValueOrScriptError<const FLandscapeTargetLayerSettings*> TargetLayer = FindTargetLayerSettings(Landscape, TargetLayerName, ArgName);
	if (TargetLayer.HasError())
	{
		return TargetLayer;
	}

	if (TargetLayer.GetValue()->LayerInfoObj == nullptr)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("target layer '%s' has no layer info. Call SetTargetLayerInfo() first."),
			*TargetLayerName.ToString()));
	}

	return MakeValue(TargetLayer.GetValue()->LayerInfoObj.Get());
}

FSuccessOrScriptError ValidateLayerInfoArgFitsTargetLayerName(FName TargetLayerName, const ULandscapeLayerInfoObject& LayerInfo, FStringView ArgName)
{
	if (LayerInfo.GetLayerName() != TargetLayerName)
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("layer info '%s' is for layer '%s', not '%s'"),
			*LayerInfo.GetName(), *LayerInfo.GetLayerName().ToString(), *TargetLayerName.ToString()));
	}

	return MakeValue();
}

FSuccessOrScriptError ValidateTargetLayerArgIsNotVisibilityLayer(FName TargetLayerName, FStringView ArgName)
{
	if ((ALandscapeProxy::VisibilityLayer != nullptr) && (TargetLayerName == ALandscapeProxy::VisibilityLayer->GetLayerName()))
	{
		return FScriptError::ForArg(ArgName, FString::Printf(TEXT("'%s' is the visibility layer, which this function does not accept."), *TargetLayerName.ToString()));
	}

	return MakeValue();
}
#endif // WITH_EDITOR

namespace Private
{

FPropertyClampRange GetPropertyClampRange(const FProperty& Property)
{
	FPropertyClampRange ClampRange;
#if WITH_METADATA
	const auto ReadLimit = [&Property](const TCHAR* Key, TOptional<double>& OutLimit)
	{
		double Limit = 0.0;
		if (const FString* Text = Property.FindMetaData(Key); (Text != nullptr) && LexTryParseString(Limit, **Text))
		{
			OutLimit = Limit;
		}
	};
	ReadLimit(TEXT("ClampMin"), ClampRange.Min);
	ReadLimit(TEXT("ClampMax"), ClampRange.Max);
#endif // WITH_METADATA
	return ClampRange;
}

const FProperty& FindPropertyChecked(const UStruct* OwnerStruct, FName PropertyName)
{
	check(OwnerStruct != nullptr);
	const FProperty* Property = FindFProperty<FProperty>(OwnerStruct, PropertyName);
	checkf(Property != nullptr, TEXT("%s has no property named %s"), *OwnerStruct->GetName(), *PropertyName.ToString());
	return *Property;
}

const FProperty& FindPropertyByOffsetChecked(const UStruct* OwnerStruct, int32 Offset)
{
	check(OwnerStruct != nullptr);
	for (TFieldIterator<FProperty> It(OwnerStruct); It; ++It)
	{
		// Bitfield bools share an offset, but a pointer to a bitfield member cannot be formed, so the first match is the only one
		if (It->GetOffset_ForInternal() == Offset)
		{
			return **It;
		}
	}

	checkf(false, TEXT("%s has no property at offset %d: the member is not a UPROPERTY"), *OwnerStruct->GetName(), Offset);
	return *OwnerStruct->PropertyLink;
}

} // namespace Private

} // namespace UE::Landscape
