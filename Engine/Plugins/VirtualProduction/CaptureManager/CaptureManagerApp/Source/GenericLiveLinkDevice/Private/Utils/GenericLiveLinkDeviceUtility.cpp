// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericLiveLinkDeviceUtility.h"

namespace UE::CaptureManager::Private
{

FString ErrorOriginToString(FTakeMetadataParserError::EOrigin InOrigin)
{
	switch (InOrigin)
	{
		case FTakeMetadataParserError::Reader:
			return TEXT("Reader");
		case FTakeMetadataParserError::Validator:
			return TEXT("Validator");
		case FTakeMetadataParserError::Parser:
		default:
			return TEXT("Parser");
	}
}

}