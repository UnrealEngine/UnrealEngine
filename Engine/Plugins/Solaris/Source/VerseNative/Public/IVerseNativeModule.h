// Copyright Epic Games, Inc. All Rights Reserved. 
#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "VerseFunctionReport.h"
#if !WITH_VERSE_BPVM || defined(__INTELLISENSE__)
#include "VerseVM/VVMContext.h"
#endif

class ISolarisRuntime;
class UPackage;
struct FTopLevelAssetPath;
struct FVniPackageDesc;
struct FVniTypeDesc;
namespace _Verse_Private___ 
{
struct FVniPackageAutoRegistrar;
struct FVniTypeAutoRegistrar;
}

#if !WITH_VERSE_BPVM
namespace Verse
{
struct VPackage;
}
#endif

/**
 * Interface for VNI generated code to bind through. 
 * It is not expected that anyone, other than generated C++ should need to 
 * interact with this module.
 *
 * Created as a standalone module to facilitate the expected load timing -- 
 * generated code should be binding after this module has loaded.
 */
class IVerseNativeModule : public IModuleInterface
{
public:
	FVerseFunctionReport RuntimeFunctionReport;

	inline static const FName NAME_VerseNative = FName("VerseNative");

	static IVerseNativeModule* GetPtr()
	{
		return FModuleManager::GetModulePtr<IVerseNativeModule>(NAME_VerseNative);
	}
	static IVerseNativeModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IVerseNativeModule>(NAME_VerseNative);
	}

	/**
	 * Virtual module interface
	 */

	virtual TArray<const FVniPackageDesc*> GetAllVniPackages() const = 0;
	virtual const FVniPackageDesc* FindVniPackage(FName ModuleName) const = 0;
	virtual bool DoesPluginContainVniPackages(FName Plugin) const = 0;

	enum class EVniJitTask { Build, ReLink };
	DECLARE_DELEGATE_TwoParams(FVniPackageJitDelegate, TArrayView<const FVniPackageDesc*>, EVniJitTask);
	virtual void RegisterVniPackageJitDelegate(FVniPackageJitDelegate Delegate) = 0;
	virtual void UnregisterVniPackageJitDelegate() = 0;

	DECLARE_DELEGATE_OneParam(FVniPackagePurgeDelegate, const FVniPackageDesc*);
	virtual void RegisterVniPackagePurgeDelegate(FVniPackagePurgeDelegate Delegate) = 0;
	virtual void UnregisterVniPackagePurgeDelegate() = 0;

#if WITH_VERSE_BPVM
	virtual bool TryBindVniType(const TSharedRef<ISolarisRuntime>& OwningRuntime, UField* Type) = 0;
#endif
#if !WITH_VERSE_BPVM || defined(__INTELLISENSE__)
	virtual bool TryBindVniType(Verse::VPackage& Package, UStruct* Type) = 0;
	virtual bool TryBindVniModule(Verse::VPackage& Package, const FTopLevelAssetPath& Path) = 0;
#endif	
private:
	friend _Verse_Private___::FVniPackageAutoRegistrar;
	friend _Verse_Private___::FVniTypeAutoRegistrar;

	VERSENATIVE_API static void RegisterVniPackage(_Verse_Private___::FVniPackageAutoRegistrar*);
	VERSENATIVE_API static void UnregisterVniPackage(_Verse_Private___::FVniPackageAutoRegistrar*);

	VERSENATIVE_API static void RegisterVniType(_Verse_Private___::FVniTypeAutoRegistrar*);
	VERSENATIVE_API static void UnregisterVniType(_Verse_Private___::FVniTypeAutoRegistrar*);
};
