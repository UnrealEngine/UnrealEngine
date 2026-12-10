// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CompilerPluginStore.h"

#include "Commands/ASDToolCommands.h"   // LogASDTool
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace ASDTool
{

static constexpr const TCHAR* ASDCompilerPluginsManifestName = TEXT("ASDCompilerPlugins.json");
static constexpr const TCHAR* PreviewPluginDescriptorName = TEXT("D3D12StateObjectCompilerPlugin.json");
static constexpr int32 SupportedManifestSchemaVersion = 2;

/** True for a relative '/'-separated path without empty, '.' or '..' components. Components ending
 *  in '.' or ' ' are rejected too, since Win32 path normalization strips those characters. */
static bool IsSafeRelativePath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")) || Path.StartsWith(TEXT("/")))
	{
		return false;
	}

	TArray<FString> Components;
	Path.ParseIntoArray(Components, TEXT("/"), false);
	for (const FString& Component : Components)
	{
		if (Component.IsEmpty() || Component.EndsWith(TEXT(".")) || Component.EndsWith(TEXT(" ")))
		{
			return false;
		}
	}
	return true;
}

/** True for a single safe folder name (IHV or version folder). */
static bool IsSafeFolderName(const FString& Name)
{
	return IsSafeRelativePath(Name) && !Name.Contains(TEXT("/"));
}

/** Family names become PSDB output folders after ASDCore::SanitizeAdapterFamilyName, which keeps
 *  dots and spaces; reject names Win32 would collapse ('.', '..', trailing '.' or ' ') so a family
 *  always addresses its own folder under OutputDir. They are also passed quoted on the compiler
 *  command line, so quotes, backslashes and control characters are rejected too. */
static bool IsValidFamilyName(const FString& Name)
{
	if (Name.IsEmpty() || Name.EndsWith(TEXT(".")) || Name.EndsWith(TEXT(" ")))
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (Character < 32 || Character == TEXT('"') || Character == TEXT('\\'))
		{
			return false;
		}
	}
	return true;
}

/** ABIs are decimal strings because they exceed the exact integer range of a JSON double. */
static bool TryParseABI(const FString& Text, uint64& OutABI)
{
	OutABI = 0;
	if (Text.IsEmpty())
	{
		return false;
	}

	for (const TCHAR Character : Text)
	{
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
		const uint64 Digit = uint64(Character - TEXT('0'));
		if (OutABI > (MAX_uint64 - Digit) / 10)
		{
			return false;
		}
		OutABI = OutABI * 10 + Digit;
	}
	return OutABI != 0;
}

static bool LoadJsonObjectFile(const FString& Path, const TCHAR* Description, TSharedPtr<FJsonObject>& OutRoot, FString& OutError)
{
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *Path))
	{
		OutError = FString::Printf(TEXT("%s not found: '%s'."), Description, *Path);
		return false;
	}

	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Contents);
	if (!FJsonSerializer::Deserialize(Reader, OutRoot) || !OutRoot.IsValid())
	{
		OutError = FString::Printf(TEXT("Failed to parse '%s'."), *Path);
		return false;
	}
	return true;
}

bool ValidateAdapterFamilies(const FCompilerPlugin& Plugin, FString& OutError)
{
	const FString Context = Plugin.IHVName / Plugin.CompilerVersion;
	TSet<FString> SeenFamilies;
	for (const FAdapterFamily& Family : Plugin.Families)
	{
		if (!IsValidFamilyName(Family.Name))
		{
			OutError = FString::Printf(TEXT("%s: invalid adapter family name '%s'."), *Context, *Family.Name);
			return false;
		}
		bool bAlreadySeen = false;
		SeenFamilies.Add(Family.Name, &bAlreadySeen);
		if (bAlreadySeen)
		{
			OutError = FString::Printf(TEXT("%s: family '%s' is listed more than once."), *Context, *Family.Name);
			return false;
		}
		// A family without ABIs produces no jobs but would still take a Latest:N slot.
		if (Family.ABIVersions.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s: family '%s' has no ABIs."), *Context, *Family.Name);
			return false;
		}
	}
	return true;
}

static bool ParseFamilies(
	const TArray<TSharedPtr<FJsonValue>>& FamilyValues,
	const FString& Context,
	TArray<FAdapterFamily>& OutFamilies,
	FString& OutError)
{
	for (const TSharedPtr<FJsonValue>& FamilyValue : FamilyValues)
	{
		const TSharedPtr<FJsonObject>* FamilyObject = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* ABIValues = nullptr;
		FAdapterFamily Family;
		if (!FamilyValue.IsValid() || !FamilyValue->TryGetObject(FamilyObject)
			|| !(*FamilyObject)->TryGetStringField(TEXT("name"), Family.Name)
			|| !(*FamilyObject)->TryGetArrayField(TEXT("abis"), ABIValues))
		{
			OutError = FString::Printf(TEXT("%s: family entry needs a 'name' and 'abis'."), *Context);
			return false;
		}

		for (const TSharedPtr<FJsonValue>& ABIValue : *ABIValues)
		{
			FString ABIText;
			uint64 ABI = 0;
			if (!ABIValue.IsValid() || !ABIValue->TryGetString(ABIText) || !TryParseABI(ABIText, ABI))
			{
				OutError = FString::Printf(TEXT("%s: family '%s' has an invalid ABI (expected a decimal string)."),
					*Context, *Family.Name);
				return false;
			}
			Family.ABIVersions.AddUnique(ABI);
		}
		OutFamilies.Add(MoveTemp(Family));
	}
	return true;
}

static bool ParseVersion(
	const FJsonObject& VersionObject,
	const FString& IHVName,
	const FString& IHVDir,
	FCompilerPlugin& OutPlugin,
	FString& OutError)
{
	FString Version;
	FString EntryPoint;
	const TArray<TSharedPtr<FJsonValue>>* FamilyValues = nullptr;
	if (!VersionObject.TryGetStringField(TEXT("version"), Version) || !IsSafeFolderName(Version)
		|| !VersionObject.TryGetStringField(TEXT("entryPoint"), EntryPoint) || !IsSafeRelativePath(EntryPoint)
		|| !VersionObject.TryGetArrayField(TEXT("families"), FamilyValues))
	{
		OutError = FString::Printf(
			TEXT("%s: version entry needs a folder-name 'version', a relative 'entryPoint' and 'families'."), *IHVName);
		return false;
	}

	const FString Context = IHVName / Version;
	// Check the JSON type: TryGetBoolField would coerce strings and numbers without failing.
	const TSharedPtr<FJsonValue> PrereleaseValue = VersionObject.TryGetField(TEXT("prerelease"));
	if (PrereleaseValue.IsValid())
	{
		if (PrereleaseValue->Type != EJson::Boolean)
		{
			OutError = FString::Printf(TEXT("%s: 'prerelease' must be a boolean."), *Context);
			return false;
		}
		OutPlugin.bPrerelease = PrereleaseValue->AsBool();
	}

	OutPlugin.IHVName = IHVName;
	OutPlugin.CompilerVersion = Version;
	OutPlugin.DllPath = FPaths::ConvertRelativePathToFull(IHVDir / Version / EntryPoint);
	if (!FPaths::FileExists(OutPlugin.DllPath))
	{
		OutError = FString::Printf(TEXT("%s: entry point '%s' is not on disk (is the store fully synced?)."),
			*Context, *OutPlugin.DllPath);
		return false;
	}
	return ParseFamilies(*FamilyValues, Context, OutPlugin.Families, OutError)
		&& ValidateAdapterFamilies(OutPlugin, OutError);
}

bool LoadCompilerPluginStore(const FString& PluginDir, TArray<FCompilerPlugin>& OutPlugins, FString& OutError)
{
	const FString ManifestPath = FPaths::ConvertRelativePathToFull(PluginDir / ASDCompilerPluginsManifestName);
	TSharedPtr<FJsonObject> Root;
	if (!LoadJsonObjectFile(ManifestPath, TEXT("Compiler plugin store manifest"), Root, OutError))
	{
		return false;
	}

	// Check the JSON type: TryGetNumberField would accept "2" and round 2.4.
	const TSharedPtr<FJsonValue> SchemaValue = Root->TryGetField(TEXT("schemaVersion"));
	if (!SchemaValue.IsValid() || SchemaValue->Type != EJson::Number)
	{
		OutError = FString::Printf(TEXT("'%s': missing numeric 'schemaVersion'."), *ManifestPath);
		return false;
	}
	const double SchemaVersion = SchemaValue->AsNumber();
	if (SchemaVersion != static_cast<double>(SupportedManifestSchemaVersion))
	{
		OutError = FString::Printf(TEXT("'%s': expected schemaVersion %d, found %s."),
			*ManifestPath, SupportedManifestSchemaVersion, *FString::SanitizeFloat(SchemaVersion));
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* IHVValues = nullptr;
	if (!Root->TryGetArrayField(TEXT("ihvs"), IHVValues))
	{
		OutError = FString::Printf(TEXT("'%s': missing 'ihvs' array."), *ManifestPath);
		return false;
	}

	TArray<FCompilerPlugin> Plugins;
	for (const TSharedPtr<FJsonValue>& IHVValue : *IHVValues)
	{
		const TSharedPtr<FJsonObject>* IHVObject = nullptr;
		FString IHVName;
		const TArray<TSharedPtr<FJsonValue>>* VersionValues = nullptr;
		if (!IHVValue.IsValid() || !IHVValue->TryGetObject(IHVObject)
			|| !(*IHVObject)->TryGetStringField(TEXT("name"), IHVName) || !IsSafeFolderName(IHVName)
			|| !(*IHVObject)->TryGetArrayField(TEXT("versions"), VersionValues))
		{
			OutError = FString::Printf(TEXT("'%s': IHV entry needs a folder-name 'name' and 'versions'."), *ManifestPath);
			return false;
		}

		const FString IHVDir = PluginDir / IHVName;
		for (const TSharedPtr<FJsonValue>& VersionValue : *VersionValues)
		{
			const TSharedPtr<FJsonObject>* VersionObject = nullptr;
			if (!VersionValue.IsValid() || !VersionValue->TryGetObject(VersionObject))
			{
				OutError = FString::Printf(TEXT("'%s': %s version entry is not an object."), *ManifestPath, *IHVName);
				return false;
			}

			FCompilerPlugin Plugin;
			if (!ParseVersion(**VersionObject, IHVName, IHVDir, Plugin, OutError))
			{
				OutError = FString::Printf(TEXT("'%s': %s"), *ManifestPath, *OutError);
				return false;
			}
			if (FindCompilerPlugin(Plugins, Plugin.IHVName, Plugin.CompilerVersion) != nullptr)
			{
				OutError = FString::Printf(TEXT("'%s': %s/%s is listed more than once."),
					*ManifestPath, *Plugin.IHVName, *Plugin.CompilerVersion);
				return false;
			}
			Plugins.Add(MoveTemp(Plugin));
		}
	}

	UE_LOGF(LogASDTool, Display, "Compiler plugin store '%ls': %d version(s).", *ManifestPath, Plugins.Num());
	OutPlugins = MoveTemp(Plugins);
	return true;
}

bool ReadPreviewCompilerPlugin(const FString& PluginFolder, FCompilerPlugin& OutPlugin, FString& OutError)
{
	FString FolderPath = FPaths::ConvertRelativePathToFull(PluginFolder);
	FPaths::NormalizeDirectoryName(FolderPath);
	const FString DescriptorPath = FolderPath / PreviewPluginDescriptorName;
	TSharedPtr<FJsonObject> Root;
	if (!LoadJsonObjectFile(DescriptorPath, TEXT("Preview plugin descriptor"), Root, OutError))
	{
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* Implementations = nullptr;
	if (Root->TryGetArrayField(TEXT("implementations"), Implementations))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Implementations)
		{
			const TSharedPtr<FJsonObject>* Implementation = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Implementation))
			{
				continue;
			}

			FString Platform;
			FString Architecture;
			(*Implementation)->TryGetStringField(TEXT("platform"), Platform);
			(*Implementation)->TryGetStringField(TEXT("architecture"), Architecture);
			const bool bIsWindowsX64 = Platform.Equals(TEXT("windows"), ESearchCase::IgnoreCase)
				&& Architecture.Equals(TEXT("x64"), ESearchCase::IgnoreCase);
			if (!bIsWindowsX64)
			{
				continue;
			}

			FString Vendor;
			FString Plugin;
			(*Implementation)->TryGetStringField(TEXT("vendor"), Vendor);
			(*Implementation)->TryGetStringField(TEXT("plugin"), Plugin);
			if (!IsSafeFolderName(Vendor) || !IsSafeRelativePath(Plugin))
			{
				OutError = FString::Printf(TEXT("'%s': windows/x64 implementation needs a folder-name 'vendor' and a relative 'plugin'."),
					*DescriptorPath);
				return false;
			}

			OutPlugin.DllPath = FPaths::ConvertRelativePathToFull(FolderPath / Plugin);
			OutPlugin.IHVName = Vendor;
			OutPlugin.CompilerVersion = FPaths::GetCleanFilename(FolderPath);
			OutPlugin.bPreview = true;
			if (!IsSafeFolderName(OutPlugin.CompilerVersion))
			{
				OutError = FString::Printf(TEXT("Preview plugin folder '%s' needs a version folder name (e.g. 32.0.16.2077)."), *FolderPath);
				return false;
			}
			if (!FPaths::FileExists(OutPlugin.DllPath))
			{
				OutError = FString::Printf(TEXT("Preview plugin entry point '%s' not found."), *OutPlugin.DllPath);
				return false;
			}
			return true;
		}
	}

	OutError = FString::Printf(TEXT("'%s' has no windows/x64 implementation."), *DescriptorPath);
	return false;
}

const FCompilerPlugin* FindCompilerPlugin(const TArray<FCompilerPlugin>& Plugins, const FString& IHVName, const FString& CompilerVersion)
{
	return Plugins.FindByPredicate([&IHVName, &CompilerVersion](const FCompilerPlugin& Plugin)
	{
		return Plugin.IHVName == IHVName && Plugin.CompilerVersion == CompilerVersion;
	});
}

} // namespace ASDTool
