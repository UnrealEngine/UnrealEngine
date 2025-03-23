// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/UnifiedError/UnifiedError.h"
#include "Internationalization/Text.h"
#include "Internationalization/Internationalization.h"
#include "Logging/StructuredLog.h"


namespace UE::UnifiedError
{

class FTextFormatArgsPropertyExtractor : public IErrorPropertyExtractor
{
private:
	FFormatNamedArguments& Arguments;
public:
	FTextFormatArgsPropertyExtractor(FFormatNamedArguments& InArguments) : Arguments(InArguments) 
	{
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const FStringView& PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(FText::FromString(PropertyValue.GetData())));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const FUtf8StringView& PropertyValue)  override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(FText::FromStringView(UTF8_TO_TCHAR(PropertyValue.GetData()))));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const int64 PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const int32 PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const float PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const double PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, const FText& PropertyValue) override
	{
		Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
	}
};



// FError functions

void FError::PushErrorDetails(TRefCountPtr<IErrorDetails> InErrorDetails)
{
	/*if (ErrorDetails)
	{
		InErrorDetails->SetInnerErrorDetails(ErrorDetails);
	}
	InErrorDetails->AddRef();
	ErrorDetails->ReleaseRef();*/
	if (!InErrorDetails.IsValid())
	{
		return;
	}
	InErrorDetails->SetInnerErrorDetails(ErrorDetails);
	ErrorDetails = InErrorDetails;
}

TRefCountPtr<const IErrorDetails> FError::GetInnerMostErrorDetails() const
{
	const IErrorDetails* Result = ErrorDetails;
	while (true)
	{
		if (Result->GetInnerErrorDetails())
		{
			Result = Result->GetInnerErrorDetails();
		}
		else
		{
			return Result;
		}
	}
}

FText FError::GetErrorMessage() const
{
	FFormatNamedArguments Args;
	FTextFormatArgsPropertyExtractor PropertyExtractor(Args);
	ErrorDetails->GetErrorProperties(*this, PropertyExtractor);
	return FText::Format(ErrorDetails->GetErrorFormatString(*this), Args);
}

int32 FError::GetErrorCode() const
{
	return ErrorCode;
}

int32 FError::GetModuleId() const
{
	return ModuleId;
}

class FNullErrorPropertyExtractor : public IErrorPropertyExtractor
{
public:
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FStringView& PropertyValue) override { } 
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FUtf8StringView& PropertyValue) override { }
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FText& PropertyValue) override { }
	virtual void AddProperty(const FUtf8StringView& PropertyName, const int64 PropertyValue) override { }
	virtual void AddProperty(const FUtf8StringView& PropertyName, const int32 PropertyValue) override { }
	virtual void AddProperty(const FUtf8StringView& PropertyName, const float PropertyValue) override { }
	virtual void AddProperty(const FUtf8StringView& PropertyName, const double PropertyValue) override { }
};

template<typename SearchType, typename ResultType>
class FPropertySearchVisitor : public FNullErrorPropertyExtractor
{
public:
	FPropertySearchVisitor(const FUtf8StringView& InSearchName, ResultType* InResult) : SearchName(InSearchName), Result(InResult)
	{
	}

	virtual void AddProperty(const FUtf8StringView& PropertyName, SearchType PropertyValue) override
	{
		if ((PropertyName == SearchName) && (Result != nullptr))
		{
			*Result = PropertyValue;
			bFound = true;
		}
	}

	bool WasFound() const { return bFound; }
private:

	const FUtf8StringView& SearchName;
	ResultType* Result;
	mutable bool bFound = false;
};

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, FString& Result) const
{
	FPropertySearchVisitor<const FStringView&, FString> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, FUtf8String& Result) const
{
	FPropertySearchVisitor<const FUtf8StringView&, FUtf8String> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, FText& Result) const
{
	FPropertySearchVisitor<const FText&, FText> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, int64& Result) const
{
	FPropertySearchVisitor<const int64, int64> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, int32& Result) const
{
	FPropertySearchVisitor<const int32, int32> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, double& Result) const
{
	FPropertySearchVisitor<const double, double> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

bool FError::GetDetailByKey(const FUtf8StringView& KeyName, float& Result) const
{
	FPropertySearchVisitor<const float, float> Visitor(KeyName, &Result);
	ErrorDetails->GetErrorProperties(*this, Visitor);
	return Visitor.WasFound();
}

void FError::GetErrorProperties(IErrorPropertyExtractor& Visitor) const
{
	ErrorDetails->GetErrorProperties(*this, Visitor);
}

TRefCountPtr<const FStaticErrorDetails> FError::GetStaticErrorDetails() const
{
	TRefCountPtr<const IErrorDetails> InnerMostError = GetInnerMostErrorDetails();
	check(InnerMostError.IsValid() && (InnerMostError->GetErrorDetailsTypeId() == FStaticErrorDetails::StaticGetErrorDetailsTypeId())); // innermost error should always be something static
	TRefCountPtr<const FStaticErrorDetails> StaticErrorDetails((const FStaticErrorDetails*)InnerMostError.GetReference());
	return StaticErrorDetails;
}

const FAnsiStringView& FError::GetErrorCodeString() const
{
	TRefCountPtr<const FStaticErrorDetails> StaticErrorDetails = GetStaticErrorDetails();
	return StaticErrorDetails->GetErrorCodeString();
}

const FAnsiStringView& FError::GetModuleIdString() const
{
	TRefCountPtr<const FStaticErrorDetails> StaticErrorDetails = GetStaticErrorDetails();
	return StaticErrorDetails->GetModuleIdString();
}

// Structured logging FError integration
class FCbWriterErrorPropertyExtractor : public IErrorPropertyExtractor
{
private:
	FCbWriter& Writer;
public:
	FCbWriterErrorPropertyExtractor(FCbWriter& InWriter) : Writer(InWriter) {}



public:
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FStringView& PropertyValue) override 
	{ 
		Writer.AddString(PropertyName, PropertyValue);
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FUtf8StringView& PropertyValue) override
	{
		Writer.AddString(PropertyName, PropertyValue);
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const FText& PropertyValue) override
	{
		Writer.AddString(PropertyName, PropertyValue.ToString());
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const int64 PropertyValue) override
	{
		Writer.AddInteger(PropertyName, PropertyValue);
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const int32 PropertyValue) override 
	{
		Writer.AddInteger(PropertyName, PropertyValue);
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const float PropertyValue) override
	{
		Writer.AddFloat(PropertyName, PropertyValue);
	}
	virtual void AddProperty(const FUtf8StringView& PropertyName, const double PropertyValue) override 
	{ 
		Writer.AddFloat(PropertyName, PropertyValue);
	}
};

void SerializeForLog(FCbWriter& Writer, const FError& Error)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), ANSITEXTVIEW("FError"));


	FCbWriterErrorPropertyExtractor ExtractToCbWriter(Writer);
	Error.GetErrorProperties(ExtractToCbWriter);


	// get the error message this error wants to produce
	FText ErrorMessageText = Error.GetErrorMessage();
	Writer.AddString(ANSITEXTVIEW("ErrorMessage"), ErrorMessageText.ToString());

	// build up a formatted error string including some additional information about the error
	TRefCountPtr<const FStaticErrorDetails> StaticErrorDetails = Error.GetStaticErrorDetails();
	FFormatNamedArguments ErrorMessageArgs;
	FTextFormatArgsPropertyExtractor ExtractToFTextArgs(ErrorMessageArgs);
	StaticErrorDetails->GetErrorProperties(Error, ExtractToFTextArgs);;
	ErrorMessageArgs.Add(TEXT("ErrorMessage"), ErrorMessageText);

	
	Writer.AddString(ANSITEXTVIEW("ErrorFormatString"), StaticErrorDetails->GetErrorFormatString(Error).ToString());
	Writer.AddString("$text", FText::Format(NSLOCTEXT("UnifiedError", "StructuredLogErrorMessage", "{ModuleIdString}.{ErrorCodeString}({ModuleId}.{ErrorCode}): {ErrorMessage}"), ErrorMessageArgs).ToString());

	Writer.EndObject();
}

// FRefCountedErrorDetails fucntions
FRefCountedErrorDetails::~FRefCountedErrorDetails()
{
}

// FDynamicErrorDetails functions

FDynamicErrorDetails::FDynamicErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails)
{
	InnerErrorDetails = InInnerErrorDetails;
}
FDynamicErrorDetails::~FDynamicErrorDetails() 
{
}

const FText& FDynamicErrorDetails::GetErrorFormatString(const FError & Error) const
{
	check(InnerErrorDetails);
	return InnerErrorDetails->GetErrorFormatString(Error);
}
/*

const FUtf8String& FDynamicErrorDetails::GetErrorName(const FError& Error) const
{
	check(InnerErrorDetails);
	return InnerErrorDetails->GetErrorName(Error);
}
*/


void FDynamicErrorDetails::GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const
{
	InnerErrorDetails->GetErrorProperties(Error, OutProperties);
}

void FDynamicErrorDetails::SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails)
{
	InnerErrorDetails = InInnerErrorDetails;
}

// FStaticErrorDetails functions

FStaticErrorDetails::FStaticErrorDetails(const FAnsiStringView& InErrorName, const FAnsiStringView& InModuleName, const FText& InErrorFormatString) : ErrorName(InErrorName), ModuleName(InModuleName), ErrorFormatString(InErrorFormatString)
{
}


/*
FStaticErrorDetails::FStaticErrorDetails(const FUtf8StringView& InErrorName, const FText& InErrorFormatString)
{
	ErrorName = InErrorName.GetData();
	ErrorFormatString = InErrorFormatString;
}*/

void FStaticErrorDetails::GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const
{
	OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCodeString"), ErrorName);
	OutProperties.AddProperty(UTF8TEXTVIEW("ModuleIdString"), ModuleName);
	OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
	OutProperties.AddProperty(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
}

const FAnsiStringView& FStaticErrorDetails::GetErrorCodeString() const
{
	return ErrorName;
}

const FAnsiStringView& FStaticErrorDetails::GetModuleIdString() const
{
	return ModuleName;
}

const FText& FStaticErrorDetails::GetErrorFormatString(const FError& Error) const
{
	return ErrorFormatString;
}

// FErrorDetailsRegistry
uint32 FErrorDetailsRegistry::RegisterDetails(const FAnsiStringView& ErrorDetailsName, TFunction<IErrorDetails*()> CreationFunction)
{
	uint32 DetailsId = FCrc::StrCrc32<FAnsiStringView::ElementType>(ErrorDetailsName.GetData());
	CreateFunctions.Add(DetailsId, CreationFunction);
	return DetailsId;
}


} // namespace UE::Error


FString LexToString(const UE::UnifiedError::FError& Error)
{
	return Error.GetErrorMessage().ToString();
}