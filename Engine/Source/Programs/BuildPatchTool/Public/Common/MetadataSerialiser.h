// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Interfaces/IBuildManifest.h"

enum class EMetadataOutputFormat
{
	Human = 0,
	Json,
	InvalidOrMax
};

enum class EMetadataOutputEncoding
{
	Utf8 = 0,
	Utf16,
	InvalidOrMax
};

bool LexFromString(EMetadataOutputFormat& OutValue, const TCHAR* Buffer);
bool LexFromString(EMetadataOutputEncoding& MetadataOutputEncoding, const TCHAR* Buffer);

class FMetadataSerialiser
{
public:
	static void SerialiseMetadata(const IBuildManifest& Manifest, FArchive* Archive, EMetadataOutputFormat OutputFormat, EMetadataOutputEncoding OutputEncoding);
	static bool SerialiseMetadata(const IBuildManifest& Manifest, const FString& OutputFilename, EMetadataOutputFormat OutputFormat, EMetadataOutputEncoding OutputEncoding);

	// Command line parsing helpers.
	static EMetadataOutputFormat GetOutputFormatFromString(const FString& StringOutputFormat);
	static EMetadataOutputEncoding GetOutputEncodingFromString(const FString& StringOutputEncoding);
};

