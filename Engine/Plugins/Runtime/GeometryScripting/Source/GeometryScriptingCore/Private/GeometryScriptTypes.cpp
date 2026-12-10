// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryBase.h"

#include "Curve/GeneralPolygon2.h"
#include "CompGeom/ConvexDecomposition3.h"
#include "Polygroups/PolygroupSet.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GeometryScriptTypes)


static FString FindCurrentBPFunction()
{
#if WITH_EDITOR
	const FBlueprintContextTracker* ContextTracker = FBlueprintContextTracker::TryGet();
	if (ContextTracker && !ContextTracker->GetCurrentScriptStack().IsEmpty())
	{
		TStringBuilder<256> StringBuilder;
		ContextTracker->GetCurrentScriptStack().Last()->GetStackDescription(StringBuilder);
		return StringBuilder.ToString();
	}
#endif
	return {};
}

FGeometryScriptDebugMessage UE::Geometry::MakeScriptError(EGeometryScriptErrorType ErrorTypeIn, const FText& MessageIn)
{
	FString CurrentBPFunction = FindCurrentBPFunction();
	
	if (CurrentBPFunction.IsEmpty())
	{
		UE_LOGF(LogGeometry, Error, "%ls", *MessageIn.ToString() );
	}
	else
	{
		UE_LOGF(LogGeometry, Error, "%ls [Called from: %ls]", *MessageIn.ToString(), *CurrentBPFunction);
	}

	return FGeometryScriptDebugMessage{ EGeometryScriptDebugMessageType::ErrorMessage, ErrorTypeIn, MessageIn };
}

FGeometryScriptDebugMessage UE::Geometry::MakeScriptWarning(EGeometryScriptErrorType WarningTypeIn, const FText& MessageIn)
{
	FString CurrentBPFunction = FindCurrentBPFunction();
	
	if (CurrentBPFunction.IsEmpty())
	{
		UE_LOGF(LogGeometry, Warning, "%ls", *MessageIn.ToString() );
	}
	else
	{
		UE_LOGF(LogGeometry, Warning, "%ls [Called from: %ls]", *MessageIn.ToString(), *CurrentBPFunction);
	}
	
	return FGeometryScriptDebugMessage{ EGeometryScriptDebugMessageType::WarningMessage, WarningTypeIn, MessageIn };
}






void UE::Geometry::AppendError(UGeometryScriptDebug* Debug, EGeometryScriptErrorType ErrorTypeIn, const FText& MessageIn)
{
	FGeometryScriptDebugMessage Result = MakeScriptError(ErrorTypeIn, MessageIn);
	if (Debug != nullptr)
	{
		Debug->Append(Result);
	}
}

void UE::Geometry::AppendWarning(UGeometryScriptDebug* Debug, EGeometryScriptErrorType WarningTypeIn, const FText& MessageIn)
{
	FGeometryScriptDebugMessage Result = MakeScriptWarning(WarningTypeIn, MessageIn);
	if (Debug != nullptr)
	{
		Debug->Append(Result);
	}
}

void UE::Geometry::AppendError(TArray<FGeometryScriptDebugMessage>* DebugMessages, EGeometryScriptErrorType ErrorType, const FText& Message)
{
	FGeometryScriptDebugMessage Result = MakeScriptError(ErrorType, Message);
	if (DebugMessages != nullptr)
	{
		DebugMessages->Add(Result);
	}
}

void UE::Geometry::AppendWarning(TArray<FGeometryScriptDebugMessage>* DebugMessages, EGeometryScriptErrorType WarningType, const FText& Message)
{
	FGeometryScriptDebugMessage Result = MakeScriptWarning(WarningType, Message);
	if (DebugMessages != nullptr)
	{
		DebugMessages->Add(Result);
	}
}


void FGeometryScriptSphereCovering::Reset()
{
	// Only reuse the covering when nothing else references it, so copies of this struct keep their data
	if (Spheres.IsUnique() == false)
	{
		Spheres = MakeShared<UE::Geometry::FSphereCovering>();
	}
	Spheres->Reset();
}


bool FGeometryScriptGroupLayer::CheckExists(const UE::Geometry::FDynamicMesh3& Mesh) const
{
	return UE::Geometry::FPolygroupLayer{ bDefaultLayer, ExtendedLayerIndex }.CheckExists(&Mesh);
}


void FGeometryScriptGeneralPolygonList::Reset(int32 Num)
{
	// Only reuse the array when nothing else references it, so copies of this struct keep their data
	if (Polygons.IsUnique() == false)
	{
		Polygons = MakeShared<TArray<UE::Geometry::FGeneralPolygon2d>>();
	}
	Polygons->Reset(Num);
}
