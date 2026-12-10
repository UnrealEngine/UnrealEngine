// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/AES.h"

/**
 * Unified config helpers for IoStoreDependencyViewer
 * Centralizes path resolution for zen.exe, OidcToken.exe, and related config
 */
namespace IoStoreConfig
{
	/**
	 * Find zen.exe path with fallback search:
	 * 1. Config setting (Engine.ini [IoStoreDependencyViewer] ZenExePath)
	 * 2. Application directory
	 * 3. Project directory (if -projectdir= specified)
	 * @param OutPath - Resolved path (may not exist - use ValidateZenExe to check)
	 * @return true if a path was resolved (not validated for existence)
	 */
	bool FindZenExePath(FString& OutPath);

	/**
	 * Find OidcToken.exe path with fallback search:
	 * 1. Config setting (Engine.ini [IoStoreDependencyViewer] OidcTokenExePath)
	 * 2. ../DotNET/OidcToken/win-x64/OidcToken.exe (relative to app directory)
	 * 3. Project directory (if -projectdir= specified)
	 * 4. Same directory as zen.exe (if provided)
	 * @param OutPath - Resolved path (may not exist)
	 * @param ZenExePath - Optional zen.exe path to check alongside (for fallback #4)
	 * @return true if a path was resolved
	 */
	bool FindOidcTokenExePath(FString& OutPath, const FString& ZenExePath = FString());

	/**
	 * Validate that zen.exe exists and optionally show error dialog if missing
	 * @param ZenExePath - Path to validate
	 * @param bShowDialog - Show error dialog to user (default true)
	 * @return true if zen.exe exists
	 */
	bool ValidateZenExe(const FString& ZenExePath, bool bShowDialog = true);

	/**
	 * Validate that OidcToken.exe exists (warning only - not fatal)
	 * @param OidcExePath - Path to validate
	 * @param bShowWarning - Show warning if missing (default true)
	 * @return true if OidcToken.exe exists
	 */
	bool ValidateOidcTokenExe(const FString& OidcExePath, bool bShowWarning = true);

	/**
	 * Escapes a string for safe use as a command-line argument value on Windows.
	 * Implements proper Windows/CRT CommandLineToArgvW escaping rules:
	 * - Sequences of backslashes before quotes must be doubled, then the quote escaped
	 * - Trailing backslashes (before closing quote) must be doubled
	 * - Other backslashes are literal
	 * This prevents argument injection via embedded quotes.
	 * @param Argument - The string to escape
	 * @return Escaped string safe for use in command-line arguments
	 */
	FString EscapeCommandLineArgument(const FString& Argument);

	/**
	 * True only for a path that names one fixed location regardless of the process's current
	 * directory or drive. Used by the modes that download a whole build (150-200 GB) and pass
	 * `zen builds download --clean`, where resolving somewhere the caller did not mean is both a
	 * disk-space and a data-loss hazard.
	 *
	 * Accepted, by platform (this target is SupportedPlatforms(Desktop), so both matter):
	 * - Windows: "D:\foo", "D:/foo", "\\server\share", "//server/share"
	 * - Mac/Linux: "/home/user/dl"
	 *
	 * Not FPaths::IsRelative, which has no platform conditionals and so is wrong here in both
	 * directions: it calls "D:foo" rooted (it resolves against the current directory ON drive D),
	 * and it applies that same drive-letter rule on POSIX, where "D:foo" is an ordinary relative
	 * filename. -TestPathGuardUnit pins both platforms' rules.
	 *
	 * @param Path - candidate path, typically straight off the command line
	 * @return true if Path is fully qualified (e.g. "D:\foo", "D:/foo", "//server/share")
	 */
	bool IsFullyQualifiedPath(const FString& Path);

	/** The headless commands, for the unclaimed-command error: "-ListBuckets, ..., -ExportContainerAssets=<container>". */
	const FString& GetValidCommandsText();

	/**
	 * First -List* / -Export* switch (either '-' or '/' prefix, any case), as it was typed. Call it
	 * only once no headless branch has claimed the run: any such switch left then went unclaimed,
	 * whether misspelt, missing its value, or quoted so FParse::Param could not see it. Tokenised
	 * with FParse::Token, so a word inside a quoted value such as -Path="D:/My -Exports/x" is not a switch.
	 *
	 * Without this gate an unclaimed switch falls through to the GUI, which idles forever and looks
	 * like a slow headless run. Pinned by -TestPathGuardUnit.
	 *
	 * @param CommandLine - typically FCommandLine::Get()
	 * @return the offending token, or empty if there is none
	 */
	FString FindUnclaimedCommand(const TCHAR* CommandLine);

	/**
	 * Resolve configured CryptoJsonSearchPath templates against TemplateVars and return
	 * the first existing path on disk. Read-only — does NOT copy the file. Useful for
	 * UI status preview ("would the search find a crypto.json for this build?").
	 *
	 * @param TemplateVars - Map of variable names to values for template substitution
	 * @return Resolved absolute path of the first match, or empty string if no match
	 */
	FString FindCryptoJsonInSearchPaths(const TMap<FString, FString>& TemplateVars);

	/**
	 * Try to load crypto.json from configured search paths.
	 * Reads path templates from Engine.ini [IoStoreDependencyViewer] +CryptoJsonSearchPath entries.
	 * Templates are expanded using provided variables (e.g., <buildname>, <branchname>, <cl>, <platform>).
	 * Example template: "\\epicgames.net\Root\Builds\Fortnite\++Fortnite+<branchname>-CL-<cl>\<platform>\Metadata\crypto.json"
	 *
	 * @param TemplateVars - Map of variable names to values for template substitution (e.g., "buildname" -> "Fortnite-Main-CL-123")
	 * @param DownloadDirectory - Local directory to copy crypto.json into (under <Platform>/Metadata/)
	 * @return true if crypto.json was found and copied successfully
	 */
	bool TryLoadCryptoJsonFromSearchPaths(const TMap<FString, FString>& TemplateVars, const FString& DownloadDirectory);

	/**
	 * Parse branch name from a cloud build name.
	 * Examples: "Fortnite-Main-CL-123" → "Main", "Fortnite-Release-40.20-CL-456" → "Release-40.20"
	 * @param BuildName - Cloud build name
	 * @return Branch name, or full BuildName if parsing fails
	 */
	FString ParseBranchFromBuildName(const FString& BuildName);

	/**
	 * Parse changelist number from a cloud build name.
	 * Examples: "Fortnite-Main-CL-12345" → "12345", "Fortnite-Release-40.20-CL-456789" → "456789"
	 * @param BuildName - Cloud build name
	 * @return Changelist number string, or empty string if not found
	 */
	FString ParseChangelistFromBuildName(const FString& BuildName);

	/**
	 * Load encryption keys from crypto.json files in a directory.
	 * Searches all platform subdirectories (e.g., Windows/Metadata/crypto.json) and merges keys.
	 * @param DirectoryPath - Root directory containing platform subdirectories
	 * @param OutKeys - Map of encryption keys (Guid -> AES key)
	 * @return true if any crypto.json files were found and loaded
	 */
	bool LoadEncryptionKeysFromDirectory(const FString& DirectoryPath, TMap<FGuid, FAES::FAESKey>& OutKeys);

	/**
	 * Load the AES keys from a keychain file (the UnrealPak/IoStore crypto.json format), validating every entry
	 * instead of asserting as KeyChainUtilities::LoadKeyChainFromFileEx does.
	 * The primary EncryptionKey is registered under the zero GUID and, if it has a valid Guid field, under that GUID too,
	 * so it matches containers encrypted with a non-zero EncryptionKeyGuid. SecondaryEncryptionKeys keep their GUIDs.
	 * @param FilePath - Keychain file to read
	 * @param OutKeys - Receives the file's keys (emptied first)
	 * @param OutError - Reason for failure. Names FilePath verbatim: every caller resolves the
	 *                   path first -- a directory scan, or a '+'-list entry that already passed
	 *                   FPaths::FileExists -- so it cannot be key material. A new caller must
	 *                   keep that true.
	 * @return false if the file can't be read or parsed, if any entry's Key is not base64 of
	 *         FAES::FAESKey::KeySize bytes, if a SecondaryEncryptionKeys entry has no parseable
	 *         Guid, or if a GUID is registered twice with different keys. That last case is not
	 *         limited to two secondary entries: the primary is registered under the zero GUID,
	 *         and under its own Guid when it parses, before any secondary is read, so a secondary
	 *         naming either of those with a different key fails too. Pinned by the three
	 *         "Keychain: a secondary entry" tests in TestCryptoKeysUnit.cpp.
	 *         NOT false for an unparseable EncryptionKey.Guid: that warns and registers the
	 *         primary under the zero GUID only, so a container with a non-zero EncryptionKeyGuid
	 *         finds no key. Pinned by "Keychain: unparseable EncryptionKey.Guid keeps the
	 *         zero-GUID and secondary keys" in TestCryptoKeysUnit.cpp.
	 */
	bool LoadKeyChainFile(const FString& FilePath, TMap<FGuid, FAES::FAESKey>& OutKeys, FString& OutError);

	/**
	 * Parse inline keys of the form <GUID>:<base64 key>[,<GUID>:<base64 key>...].
	 * Each key must decode to exactly FAES::FAESKey::KeySize bytes.
	 * @param KeySpec - Comma-separated key list
	 * @param OutKeys - Receives the parsed keys (emptied first)
	 * @param OutError - Reason for failure; identifies entries by index and never contains key material
	 * @return false if the list is empty or any entry is invalid
	 */
	bool ParseInlineCryptoKeys(const FString& KeySpec, TMap<FGuid, FAES::FAESKey>& OutKeys, FString& OutError);

	/**
	 * Set the keys supplied on the command line (-cryptokeys / -cryptokey). Every container load merges these over
	 * the keys it finds in the load directory. Call before starting any load; replaces previously set keys.
	 * @param KeyChainFiles - '+'-separated keychain file paths (may be empty); a '+' that is part of an existing
	 *                        file's path is not treated as a separator
	 * @param InlineKeys - ParseInlineCryptoKeys format (may be empty)
	 * @param OutError - Reason for failure. Never contains an UNRESOLVED KeyChainFiles value: such
	 *                   a value may be a mistyped -cryptokey, and no content test can tell a key
	 *                   from a dense path (any 43 base64 characters decode to a key, and '+' is
	 *                   both the list separator and a base64 character). It reports how many
	 *                   entries resolved instead -- not a segment count, which is meaningless once
	 *                   a path containing '+' has been rejoined. A path that DOES resolve is named
	 *                   in full by LoadKeyChainFile, which is where a real diagnostic comes from.
	 *                   Pinned by the "Error text:" tests in TestCryptoKeysUnit.cpp.
	 * Differing primary (zero-GUID) keys across files keep the first file's; an inline zero-GUID key replaces it.
	 * @return false if any file or key is invalid, or a GUID is given twice with different keys.
	 *         No keys are set. The zero GUID is exempt only ACROSS sources, per the line above;
	 *         WITHIN one -cryptokey list it is not, because ParseInlineCryptoKeys runs AddUniqueKey
	 *         on every entry, so "0000...:K1,0000...:K2" fails the whole call. Pinned by the two
	 *         "duplicate zero-GUID inline keys" tests in TestCryptoKeysUnit.cpp.
	 */
	bool SetCommandLineEncryptionKeys(const FString& KeyChainFiles, const FString& InlineKeys, FString& OutError);

	/** Keys set by SetCommandLineEncryptionKeys. */
	const TMap<FGuid, FAES::FAESKey>& GetCommandLineEncryptionKeys();

	/**
	 * Add Overrides to InOutKeys. An override replaces an existing key with the same GUID; a differing replaced key
	 * is logged by GUID.
	 */
	void MergeEncryptionKeys(const TMap<FGuid, FAES::FAESKey>& Overrides, TMap<FGuid, FAES::FAESKey>& InOutKeys);

	/**
	 * Parameters for loading a cloud build. Can be populated from download.ini or from CLI args.
	 */
	struct FCloudBuildConfig
	{
		FString Namespace;
		FString BucketId;
		FString BuildId;
		FString Host;
		FString BuildName;
		FString Changelist;
		FString Platforms;       // Comma-separated platform names
		FString DownloadDirectory;
		bool bPartialDownload = false;
	};

	/**
	 * Parse a download.ini file into a FCloudBuildConfig.
	 * Sets DownloadDirectory to the directory containing the ini file.
	 * @param IniPath - Path to download.ini
	 * @param OutConfig - Parsed config
	 * @return true if required fields (Namespace, BucketId, BuildId) were found
	 */
	bool ParseDownloadIni(const FString& IniPath, FCloudBuildConfig& OutConfig);

	/**
	 * Load encryption keys for a cloud build by searching configured crypto.json paths.
	 * Uses build name and platform info to resolve template variables.
	 * @param Config - Cloud build config with build name, changelist, and platforms
	 */
	void LoadCryptoKeysForBuild(const FCloudBuildConfig& Config);

	/**
	 * Scan a download directory for platform subdirectories (those containing a Metadata/ subfolder).
	 * Excludes hidden directories, "PartCache", and "FortniteGame".
	 * @param DownloadPath - Root download directory to scan
	 * @return Array of platform directory names found (e.g., "Windows", "WindowsServer")
	 */
	TArray<FString> ScanPlatformDirectories(const FString& DownloadPath);

	/**
	 * Write a download.ini file from a FCloudBuildConfig.
	 * Writes all CloudBuild section keys needed by ParseDownloadIni.
	 * @param DownloadPath - Directory to write download.ini into
	 * @param Config - Config to serialize
	 * @return true if file was written successfully
	 */
	bool WriteDownloadIni(const FString& DownloadPath, const FCloudBuildConfig& Config);

	/**
	 * Delete the PartCache directory under BaseDownloadDirectory if it exists.
	 * Zen struggles with stale PartCache files, so this should be called before loading.
	 * @param BaseDownloadDirectory - Directory containing the PartCache subfolder
	 */
	void CleanupPartCache(const FString& BaseDownloadDirectory);
}
