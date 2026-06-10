// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dom/JsonValue.h"

// Forward declarations.
class UObject;
namespace Verse {
struct FRunningContext;
enum class EVisitState;
}

namespace UE::Verse
{

VERSENATIVE_API bool ObjectToJson(const UObject* ForObject, FString& OutJsonString);
VERSENATIVE_API TSharedPtr<FJsonObject> ObjectToJson(const UObject* ForObject, ::Verse::FRunningContext* Context = nullptr);

} // namespace UE::Verse
