// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "ManifestBakerTest.generated.h"

/** Fixture toolset used by the manifest baker spec. */
UCLASS(Blueprintable, Hidden)
class UManifestBakerTestToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/** Documented tool with a typed parameter. */
	UFUNCTION(meta = (AICallable), Category = Fake)
	static FString DocumentedTool(const FString& InText)
	{
		return InText;
	}

	/** Tool taking a default-valued parameter. */
	UFUNCTION(meta = (AICallable), Category = Fake)
	static int32 ToolWithDefault(int32 Value = 42)
	{
		return Value;
	}

	/** Tool with a custom-named WorldContext parameter. */
	UFUNCTION(meta = (AICallable, WorldContext = "WorldRef"), Category = Fake)
	static int32 ToolWithWorldContext(UObject* WorldRef, int32 Value)
	{
		return Value;
	}

	/** Tool with a reference param that explicitly defaults to null. */
	UFUNCTION(meta = (AICallable), Category = Fake)
	static FString ToolWithNullableRef(UObject* MaybeNull = nullptr)
	{
		return MaybeNull ? MaybeNull->GetName() : FString();
	}

	/** Tool tagged AIRuntimeCallable; must be registered in cooked builds too. */
	UFUNCTION(meta = (AIRuntimeCallable), Category = Fake)
	static FString RuntimeTool(const FString& InText)
	{
		return InText;
	}

	UFUNCTION(meta = (AIIgnore))
	static void NotATool() {}
};
