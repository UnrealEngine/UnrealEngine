// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UMaterialExpression;
class UObject;
struct FExpressionInput;

// Returns the name of the input of Expression, empty if Input is not one of its inputs. Slow, only call when reporting an
// error.
FName SlowFindInputName(UMaterialExpression* Expression, const FExpressionInput* Input);

// Appends the packages that Object's package depends on but that do not exist on disk, e.g. a material function that
// failed to load. Appends nothing if there are none. Slow, only call when reporting an error.
void AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage);

#endif // WITH_EDITOR
