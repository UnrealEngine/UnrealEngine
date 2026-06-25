// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseAssetReflection.h"

#include "NiagaraCommon.h"
#include "INiagaraVerseReflectionUtilities.h"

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

		FNiagaraVariableBase GetNiagaraVariable() const { return NiagaraVariable; }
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

	TOptional<FConvertedVariable> TryConvertVariable(const FNiagaraVariable& InVariable) const;
	TOptional<FConvertedVariable> TryConvertVariable(const FNiagaraParameterStore& ParameterStore, FNiagaraVariableBase InVariable) const;

	void AddDependenciesForPackage(const TSharedRef<const FVersePackageInfo>& PackageInfo, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const;
	void AddDependenciesForVariable(const FConvertedVariable& Variable, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const;
	void AddDependenciesForVariables(TConstArrayView<FConvertedVariable> Variables, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output) const;

private:
	void WriteCodeForVariablesInternal(uLang::CUTF8StringBuilder& StringBuilder, TSet<uLang::CUTF8String>& UsingPaths, TSet<uLang::CUTF8String>& DependencyPackages, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables, const TSharedPtr<const FVersePackageInfo>& InterfacePackage) const;
public:
	void WriteCodeForVariables(uLang::CUTF8StringBuilder& StringBuilder, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables) const;
	void WriteCodeForInterfaceVariables(uLang::CUTF8StringBuilder& StringBuilder, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output, Verse::FIndent Indent, TConstArrayView<FConvertedVariable> VerseVariables, const TSharedRef<const FVersePackageInfo>& InterfacePackage) const;
	uLang::CUTF8String WriteFunctionArgumentsForVariables(TConstArrayView<FConvertedVariable> Variables) const;

	static const FVerseParticleReflectionUtils* Get();
	static bool ForceEnableReflection();

	// Registers the runtime Niagara<->Verse struct type converters. Called by both reflection paths.
	static void RegisterRuntimeTypeConverters();

private:
	TArray<TSharedRef<FVariableConversion>> VariableConversions;
};
#endif //WITH_VERSE_COMPILER
} //namespace verse::ParticleReflection
