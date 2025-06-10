// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Experimental/UnifiedError/UnifiedError.h"
#include "UObject/UObjectGlobals.h"


DECLARE_ERROR_MODULE(StreamableManager, 0x10);


//DECLARE_ERROR_ONEPARAM(PackageLoadFailed, 1, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadError", "Failed to load package {PackageName}"), FString, PackageName, TEXT("Unknown"));

/*


	DECLARE_ERROR_INTERNAL(PackageLoadFailed, 1, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadError", "Failed to load package {PackageName}")) \
	namespace UE::UnifiedError { namespace StreamableManager { \
			struct FPackageLoadFailed \
			{\
				FString PackageName;\
			};\
	}}\
	DECLARE_ERRORSTRUCT_FEATURES(StreamableManager, FPackageLoadFailed);\
	inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::StreamableManager::FPackageLoadFailed& Context)\
	{\
		Writer.BeginObject();\
		Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::StreamableManager::FPackageLoadFailed>::GetErrorContextTypeNameAsString());\
		Writer.AddString(ANSITEXTVIEW("$format"),  NSLOCTEXT("StreamableManager", "PackageLoadError", "Failed to load package {PackageName}").ToString());\
		Writer.AddString(ANSITEXTVIEW("PackageName"), Context.PackageName);\
		Writer.EndObject();\
	}\
	namespace UE::UnifiedError { namespace StreamableManager { namespace PackageLoadError { \
			inline const int32 ErrorCodeId = UE::UnifiedError::FErrorRegistry::Get().RegisterErrorCode(TEXTVIEW("PackageLoadFailed"), UE::UnifiedError::StreamableManager::StaticModuleId, 1); \
			FORCEINLINE int32 GetErrorCodeId() \
			{\
				return ErrorCodeId; \
			}\
			FORCEINLINE FError MakeError(FString PackageName = TEXT("Unknown")) \
			{ \
				FError Error = FError(UE::UnifiedError::StreamableManager::StaticModuleId, 1, UE::UnifiedError::StreamableManager::PackageLoadFailed::GetStaticErrorDetails().GetReference()); \
				FPackageLoadFailed Context = { PackageName };\
				Error.PushErrorContext(Context); \
				return Error; \
			} \
			FORCEINLINE const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}

*/


DECLARE_ERROR_ONEPARAM(PackageLoadFailed, 1, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadError", "Failed to load package {PackageName}"), FString, PackageName, TEXT("Unknown"));
DECLARE_ERROR_ONEPARAM(PackageLoadCanceled, 2, StreamableManager, NSLOCTEXT("StreamableManager", "PackageLoadCancelled", "Async load canceled {PackageName}"), FString, PackageName, TEXT("Unknown"));
DECLARE_ERROR(DownloadError, 3, StreamableManager, NSLOCTEXT("StreamableManager", "DownloadError", "Failed to download"));
DECLARE_ERROR_ONEPARAM(PackageNameInvalid, 4, StreamableManager, NSLOCTEXT("StreamableManager", "PackageNameInvalid", "Found invalid package name {InvalidPackageName}"), FString, InvalidPackageName, TEXT("Unknown"));

DECLARE_ERROR(IoStoreNotFound, 6, StreamableManager, NSLOCTEXT("StreamableManager", "IoStoreNotFound", "IoStore did not load correctly."));
DECLARE_ERROR_ONEPARAM(SyncLoadIncomplete, 7, StreamableManager, NSLOCTEXT("StreamableManager", "SyncLoadIncomplete", "Sync load did not complete correctly for {DebugName}."), FString, DebugName, TEXT("Unknown"));

DECLARE_ERROR(AsyncLoadFailed, 8, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadFailed", "Async load failed"));
DECLARE_ERROR(AsyncLoadCancelled, 9, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadCancelled", "Async load cancelled"));
//DECLARE_ERROR_ONEPARAM(AsyncLoadUnknownError, 10, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadUnknownError", "Unknown async loading error {AsyncLoadingErrorId}."), int32, AsyncLoadingErrorId, -1);

	DECLARE_ERROR_INTERNAL(AsyncLoadUnknownError, 10, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadUnknownError", "Unknown async loading error {AsyncLoadingErrorId}.")) \
	namespace UE::UnifiedError { namespace StreamableManager { \
			struct FAsyncLoadUnknownError \
			{\
				int32 AsyncLoadingErrorId;\
			};\
	}}\
	DECLARE_ERRORSTRUCT_FEATURES(StreamableManager, FAsyncLoadUnknownError);\
	inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::StreamableManager::FAsyncLoadUnknownError& Context)\
	{\
		Writer.BeginObject();\
		Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::StreamableManager::FAsyncLoadUnknownError>::GetErrorContextTypeNameAsString());\
		Writer.AddString(ANSITEXTVIEW("$format"), NSLOCTEXT("StreamableManager", "AsyncLoadUnknownError", "Unknown async loading error {AsyncLoadingErrorId}.").ToString());\
		UE::UnifiedError::SerializeBasicToCb(Writer, ANSITEXTVIEW("AsyncLoadingErrorId"), Context.AsyncLoadingErrorId); \
		Writer.EndObject(); \
	}\
	
		namespace UE::UnifiedError {
		namespace StreamableManager {
			
			inline void GatherPropertiesForError(const UE::UnifiedError::FError& Error, const UE::UnifiedError::StreamableManager::FAsyncLoadUnknownError& Context, UE::UnifiedError::IErrorPropertyExtractor& PropertyExtractor) \
			{ \
				PropertyExtractor.AddProperty(ANSITEXTVIEW("AsyncLoadingErrorId"), Context.AsyncLoadingErrorId); \
			}\
	namespace AsyncLoadUnknownError { \
		
			FORCEINLINE FError MakeError(int32 AsyncLoadingErrorId = -1) \
			{ \
				FError Error = FError(UE::UnifiedError::StreamableManager::StaticModuleId, UE::UnifiedError::StreamableManager::AsyncLoadUnknownError::GetErrorCodeId(), UE::UnifiedError::StreamableManager::AsyncLoadUnknownError::GetStaticErrorDetails().GetReference()); \
				UE::UnifiedError::StreamableManager::FAsyncLoadUnknownError Context = {AsyncLoadingErrorId}; \
				Error.PushErrorContext(MoveTemp(Context)); \
				return Error; \
			} \
			FORCEINLINE const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}


DECLARE_ERROR(UnknownError, 11, StreamableManager, NSLOCTEXT("StreamableManager", "UnknownError", "Unknown error occured while streaming asset"));
DECLARE_ERROR(AsyncLoadNotInstalled, 12, StreamableManager, NSLOCTEXT("StreamableManager", "AsyncLoadNotInstalled", "Async load failed because the package is not installed."));

namespace UE::UnifiedError::StreamableManager
{
	class FStreamableManagerErrorDetails : public FDynamicErrorDetails
	{
		DECLARE_FERROR_DETAILS(StreamableManager, FStreamableManagerErrorDetails);
	private:
		FString SoftObjectPath;
		FText ErrorFormatString;
		FStreamableManagerErrorDetails() = default;
	public:

		FStreamableManagerErrorDetails(const FString& InSoftObjectPath) 
			: SoftObjectPath(InSoftObjectPath)
			, ErrorFormatString(NSLOCTEXT("StreamableManager", "StreamableManagerErrorDetails", "{InnerErrorMessage} Target Path: {SoftObjectPath}"))
		{
		}

		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
		{
			OutProperties.AddProperty(UTF8TEXTVIEW("SoftObjectPath"), SoftObjectPath);
			FFormatNamedArguments ErrorMessageArgs;
			UE::UnifiedError::FTextFormatArgsPropertyExtractor ExtractToFTextArgs(ErrorMessageArgs);
			GetInnerErrorDetails()->GetErrorProperties(Error, ExtractToFTextArgs);
			const FText& FormatString = GetInnerErrorDetails()->GetErrorFormatString(Error);
			FText Result =FText::Format(FormatString, ErrorMessageArgs);
			OutProperties.AddProperty(UTF8TEXTVIEW("InnerErrorMessage"), Result);
			FDynamicErrorDetails::GetErrorProperties(Error, OutProperties);
		}

		virtual const FText GetErrorFormatString(const FError& Error) const override
		{
			const FText InnerFormatString = GetInnerErrorDetails()->GetErrorFormatString(Error);

			FText MyFormatString = NSLOCTEXT("StreamableManager", "DetailsFormatString", "SoftObjectPath:{StreamableManager_FStreamableManagerErrorDetails/SoftObjectPath}");

			return FText::Join(NSLOCTEXT("StreamableManager", "DetailsFormatStringDelimiter", " "), InnerFormatString, MyFormatString);
		}

		virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const
		{
			Writer.BeginObject();
			Writer.AddString(UTF8TEXTVIEW("$type"), UTF8TEXTVIEW("FStreamableManagerErrorDetails"));
			Writer.AddString(UTF8TEXTVIEW("$format"), UTF8TEXTVIEW("(SoftObjectPath:{SoftObjectPath})"));
			Writer.AddString(UTF8TEXTVIEW("SoftObjectPath"), SoftObjectPath);
			Writer.EndObject();
		}

		const FString& GetSoftObjectPath() const { return SoftObjectPath; }

		
	};
	UE::UnifiedError::FError GetStreamableError(EAsyncLoadingResult::Type Result);



	class FStreamableManagerAdditionalContext
	{
	public:
		/*friend void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::StreamableManager::FStreamableManagerAdditionalContext& Context);
	private:*/
		FString SoftObjectPath;
	};


	inline void GatherPropertiesForError(const UE::UnifiedError::FError& Error, const UE::UnifiedError::StreamableManager::FStreamableManagerAdditionalContext& Context, UE::UnifiedError::IErrorPropertyExtractor& PropertyExtractor)
	{
		PropertyExtractor.AddProperty(ANSITEXTVIEW("SoftObjectPath"), Context.SoftObjectPath);
	}
	
}
DECLARE_ERRORSTRUCT_FEATURES(StreamableManager, FStreamableManagerAdditionalContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::StreamableManager::FStreamableManagerAdditionalContext& Context)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::StreamableManager::FStreamableManagerAdditionalContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(SoftObjectPath: {SoftObjectPath})"));
	Writer.AddString(ANSITEXTVIEW("SoftObjectPath"), Context.SoftObjectPath);
	Writer.EndObject();
}


