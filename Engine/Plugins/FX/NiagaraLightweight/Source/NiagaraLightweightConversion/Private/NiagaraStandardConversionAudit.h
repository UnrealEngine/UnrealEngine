// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"

class UNiagaraStatelessModule;
namespace NiagaraStandardConversion
{
enum class EFieldCoverage : uint8 { Mapped, Inactive, DefaultEquivalent, Unsupported, UnknownActivity };
struct FFieldAudit
{
	FName Field;
	EFieldCoverage Coverage;
	FString Value;
};
TArray<FFieldAudit> AuditModuleFields(const UNiagaraStatelessModule& Module, const TSet<FName>& Mapped);
void ReportModuleAudit(const UNiagaraStatelessModule& Module, const TSet<FName>& Mapped, TArray<FString>& Errors);
}
