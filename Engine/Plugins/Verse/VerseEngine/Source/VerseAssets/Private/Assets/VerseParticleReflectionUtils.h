// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "INiagaraVerseReflectionUtilities.h"
#include "Misc/Optional.h"
#include "NiagaraCommon.h"
#include "VerseAssetReflection.h"

class UNiagaraSystem;

namespace verse::ParticleReflection
{
#if WITH_VERSE_COMPILER
class FVerseParticleReflectionUtils : public INiagaraVerseReflectionUtilities
{
public:
	struct FVersePackageInfo
	{
		uLang::CUTF8String VerseUsingPath;
		uLang::CUTF8String VersePackagePath;
	};

	struct FVariableConversion
	{
		typedef bool(*FFormatFunction)(const FNiagaraParameterStore&, FNiagaraVariableBase, uLang::CUTF8String&);
	
		FNiagaraTypeDefinition				TypeDefinition;				// Niagara Type Definition
		uLang::CUTF8String					VerseType;					// The fully qualified Verse type
		uLang::CUTF8String					VerseUnqualifiedType;		// Unqualified Verse type
		uLang::CUTF8String					VerseTypeModifier;			// Type modifier, i.e. optional / array
		FFormatFunction						FormatValue;				// Function to Format an FNiagaraVariable to the Verse value
		uLang::CUTF8String					SetterNativeFunction;		// When generating the setter function inside Verse the native function to call
		uLang::CUTF8String					FieldType;					// Field type (assumes all fields are a single type)
		TArray<uLang::CUTF8String>			FieldMemberNames;			// Names for the fields, i.e. X, Y, Z
		uLang::CUTF8String					FieldDefaultValue;			// Default value for a field (i.e. failure value)
		TSharedPtr<const FVersePackageInfo>	VersePackageInfo;			// Optional package information for the variable
		bool								bIsArray = false;
		bool								bSupportsEquality = false;
	};

	struct FConvertedVariable
	{
	friend class FVerseParticleReflectionUtils;
	public:
		explicit FConvertedVariable(TSharedRef<const FVariableConversion> InVariableConversion) : VariableConversion(InVariableConversion) {}

		const uLang::CUTF8String& GetVerseName() const { return VerseName; }
		const uLang::CUTF8String& GetVerseAccessSpecifier() const { return VerseAccessSpecifier; }
		const uLang::CUTF8String& GetVerseValue() const { return VerseValue; }
		const uLang::CUTF8String& GetVerseCategory() const { return VerseCategory; }
		const uLang::CUTF8String& GetVerseType() const { return VariableConversion->VerseType; }
		const uLang::CUTF8String& GetVerseSetterNativeFunction() const { return VariableConversion->SetterNativeFunction; }
		bool IsArray() const { return VariableConversion->bIsArray; }
		const uLang::CUTF8String& GetFieldType() const { return VariableConversion->FieldType; }
		const TArray<uLang::CUTF8String>& GetFieldMemberNames() const { return VariableConversion->FieldMemberNames; }
		const uLang::CUTF8String& GetFieldDefaultValue() const { return VariableConversion->FieldDefaultValue; }

		// Adds this variable's Verse using-path / dependency-package (if any) to the given sets.
		void AppendDependencies(TSet<uLang::CUTF8String>& UsingPaths, TSet<uLang::CUTF8String>& DependencyPackages) const
		{
			if (VariableConversion->VersePackageInfo.IsValid())
			{
				const FVersePackageInfo& PackageInfo = *VariableConversion->VersePackageInfo;
				if (!PackageInfo.VerseUsingPath.IsEmpty())
				{
					UsingPaths.Add(PackageInfo.VerseUsingPath);
				}
				if (!PackageInfo.VersePackagePath.IsEmpty())
				{
					DependencyPackages.Add(PackageInfo.VersePackagePath);
				}
			}
		}

	private:
		FNiagaraVariableBase					NiagaraVariable;
		uLang::CUTF8String						VerseName;
		uLang::CUTF8String						VerseAccessSpecifier;
		uLang::CUTF8String						VerseValue;
		uLang::CUTF8String						VerseCategory;
		TSharedRef<const FVariableConversion>	VariableConversion;
	};

public:
	FVerseParticleReflectionUtils();

	// INiagaraVerseReflectionUtilities
	virtual ENiagaraParameterAccessLevel GetDefaultAccessLevelForVariable(const FNiagaraVariableBase& Variable) const override;
	virtual TOptional<FText> IsValidVariableName(const FString& VariableName) const override;
	virtual TOptional<FText> IsValidVariableType(const FNiagaraTypeDefinition& TypeDef) const override;
	virtual TOptional<FText> IsValidVariable(const FNiagaraVariableBase& Variable) const override;
	// INiagaraVerseReflectionUtilities

	TOptional<FText> IsValidVariableName(const FString& VariableName, const uLang::TSet<uLang::CUTF8String>& ReservedWords) const;
	TOptional<FText> IsValidVariable(const FNiagaraVariableBase& Variable, const uLang::TSet<uLang::CUTF8String>& ReservedWords) const;

	const uLang::TSet<uLang::CUTF8String> GetReservedIdentifiers() const;

	TOptional<FConvertedVariable> TryConvertVariable(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable) const;

	static bool ForceEnableReflection();

	// Hash of the console variables and process state here that change what the particle system reflector generates.
	static uint32 GetReflectionConfigHash();

	// False while the interactive editor or a commandlet other than the cook is still compiling the system: the compile can
	// add exposed parameters without a new saved hash. A cook keeps the saved exposed parameters, so it reflects before its
	// compiles finish and its cached and uncached output agree.
	static bool CanCacheReflection(const UNiagaraSystem& NiagaraSystem);

	// Call before reflecting the system's parameters. A commandlet other than the cook waits for this system's outstanding
	// compile, so its output is the compiled system's whether or not it is cached, and CanCacheReflection lets it be stored.
	static void WaitForCompile(UNiagaraSystem& NiagaraSystem);

	// Registers the runtime Niagara<->Verse struct type converters.
	static void RegisterRuntimeTypeConverters();

private:
	TArray<TSharedRef<FVariableConversion>> VariableConversions;
};

/** Binds the particle system reflector's cache to the asset registry's changes to parameter definitions. Call at module startup. */
void StartupParticleSystemKeyState();
/** Unbinds what the particle system reflector's cache binds to the asset registry. Call at module shutdown. */
void ShutdownParticleSystemKeyState();

/** The class-body line that marks the particle_system_component generated for NiagaraSystem as looping, empty for a proven one-shot. */
uLang::CUTF8String GetLoopsOverrideString(const UNiagaraSystem& NiagaraSystem);
#endif //WITH_VERSE_COMPILER
} //namespace verse::ParticleReflection
