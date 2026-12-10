// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogIoStoreDependencyViewer, Log, All);

// Test function for verifying .uondemandtoc loading
/** @return false if the directory is missing or holds no .utoc and no .uondemandtoc. */
bool TestOnDemandTocLoading(const FString& DirectoryPath);

// Test function for verifying cloud download
/** @return false if any step failed: tooling missing, query/download failed, or nothing downloaded. */
bool TestCloudDownload(const FString& DownloadPath, bool bPartial = false);

// Test function for downloading specific build from cloud
/** @return false if any step failed: tooling missing, download failed, or the result had no containers. */
bool TestCloudDownloadSpecific(const FString& Namespace, const FString& Bucket, const FString& BuildId, const FString& DownloadPath, bool bPartial = false);

// Test function for exporting TOC assets to CSV
/** @return false if a required argument is missing, the download produced no TOCs, or the CSV could not be written. */
bool TestTocToCSVFromCommandLine();

// Baseline test: Downloads full .utoc + .ucas files and exports asset data to CSV
bool RunTestBaselineUcas();

// Zen Reader Integration test: Downloads metadata, uses FIoStoreReaderZenBuild, exports to CSV
bool RunTestZenReaderIntegration();

// Partial download test: drives the same load path as the -ExportDeps -partial CLI
bool RunTestPartialDownload();

// Offline unit tests for -cryptokeys / -cryptokey parsing and keychain loading
bool RunTestCryptoKeysUnit();

/** Unit tests for IoStoreConfig::IsFullyQualifiedPath. @return false if any case failed. */
bool RunTestPathGuardUnit();

/** Unit tests for the viewer presentation decisions. @return false if any case failed. */
bool RunTestViewModelUnit();
