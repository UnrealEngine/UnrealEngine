// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "UObject/UnrealType.h"
#include "Misc/NotNull.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"
#include "Dom/JsonObject.h"
#include "JsonSchema/JsonSchemaMemberPath.h"
#include "JsonSchema/JsonSchemaPropertyFilter.h"

namespace UE::JsonSchema
{
	using FValidConstUStruct = TNotNull<const UStruct*>;
	using FValidConstFProperty = TNotNull<const FProperty*>;
	using FVisitorTarget = TVariant<FValidConstUStruct, FValidConstFProperty>;
	
	enum class EVisitorStackElementFlags : uint8
	{
		None = 0x0,
		IsRootStruct = 0x1,
		IsFunctionWorldContextProperty = 0x2
	};
	ENUM_CLASS_FLAGS(EVisitorStackElementFlags);

	struct FVisitorStackElement
	{
		explicit FVisitorStackElement(const FVisitorTarget& InVisitorTarget, 
				const EVisitorStackElementFlags InFlags,
				const FJsonSchemaMemberPath& InMemberPath, 
				const FJsonSchemaPropertyFilter& InPropertyFilter,
				const TSharedPtr<FJsonObject>& InOutputSchema) :
			VisitorTarget(InVisitorTarget),
			Flags(InFlags),
			MemberPath(InMemberPath),
			PropertyFilter(InPropertyFilter),
			OutputSchema(InOutputSchema)
		{
			if (VisitorTarget.IsType<FValidConstUStruct>())
			{
				check(!EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsFunctionWorldContextProperty));
			}
			else if (VisitorTarget.IsType<FValidConstFProperty>())
			{
				check(!EnumHasAnyFlags(Flags, EVisitorStackElementFlags::IsRootStruct));
			}
		}
		
		FVisitorTarget VisitorTarget; 
		EVisitorStackElementFlags Flags = EVisitorStackElementFlags::None;
		FJsonSchemaMemberPath MemberPath;
		FJsonSchemaPropertyFilter PropertyFilter;
		const TSharedPtr<FJsonObject> OutputSchema;
	};

	using FVisitorStack = TArray<FVisitorStackElement>; 
}
