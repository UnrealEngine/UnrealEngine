// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/UnifiedError/UnifiedError.h"
#include "Containers/AnsiString.h"
#include "Internationalization/Text.h"
#include "Internationalization/Internationalization.h"
#include "Logging/StructuredLog.h"
#include "Logging/StructuredLogFormat.h"


namespace UE::UnifiedError
{

// FError functions

void FError::PushErrorDetails(TRefCountPtr<IErrorDetails> InErrorDetails)
{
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

FText FError::GetFormatErrorText() const
{
	return ErrorDetails->GetErrorFormatString(*this);
}

const FManditoryErrorDetails* FError::GetManditoryErrorDetails() const
{


	TRefCountPtr<const IErrorDetails> CurrentIt = ErrorDetails;
	while (CurrentIt != nullptr)
	{
		TRefCountPtr<const IErrorDetails> Next = CurrentIt->GetInnerErrorDetails();
		if (Next == nullptr)
		{
			break;
		}
		CurrentIt = Next;
	}

	if (!ensure(CurrentIt.GetReference()))
	{
		return nullptr;
	}
	return (const FManditoryErrorDetails*)(CurrentIt.GetReference());


	/*const TRefCountPtr<IErrorDetails> It = ErrorDetails;
	while (const auto Next = It->GetInnerErrorDetails())
	{
		It = Next;
	}

	
	if(!ensure(It.GetReference()))
	{
		return nullptr;
	}
	return (const FManditoryErrorDetails*)(It.GetReference());*/
}

FAnsiString FError::GetModuleIdAndErrorCodeString() const
{
	return FAnsiString::Printf("%s.%s", *GetModuleIdString(), *GetErrorCodeString());
}


FAnsiString FError::GetErrorCodeString() const
{
	const FManditoryErrorDetails* ManditoryErrorDetails = GetManditoryErrorDetails();
	check(ManditoryErrorDetails);
	return ManditoryErrorDetails->GetErrorCodeString(*this);
}

FAnsiString FError::GetModuleIdString() const
{
	const FManditoryErrorDetails* ManditoryErrorDetails = GetManditoryErrorDetails();
	check(ManditoryErrorDetails);
	return ManditoryErrorDetails->GetModuleIdString(*this);
}



#define USE_STRUCTURED_LOG_FOR_FERRORMESSAGE 1
#define USE_LOCALIZED_STRUCTURED_LOG_FOR_FERRORMESSAGE 1



FText FError::GetErrorMessage(bool bIncludeContext) const
{

#if USE_STRUCTURED_LOG_FOR_FERRORMESSAGE

	FText FormatText = FText::Join(FText::FromString(": "), NSLOCTEXT("UnifiedError", "DefaultLogPrepend", "{Root/ModuleIdString}.{Root/ErrorCodeString}"), GetFormatErrorText());

	if (bIncludeContext)
	{
		TArray<FText> AdditionalContext;
		AdditionalContext.Add(FormatText);

		const IErrorDetails* DetailsIt = ErrorDetails.GetReference();
		while (DetailsIt != nullptr)
		{
			if (DetailsIt->ShouldIncludeInContextMessage())
			{
				AdditionalContext.Add(FText::FromString(FUtf8String::Printf("(%s:{%s})", DetailsIt->GetErrorDetailsTypeNameForLog().GetData(), DetailsIt->GetErrorDetailsTypeNameForLog().GetData())));
				
			}
			const IErrorDetails* Next = DetailsIt->GetInnerErrorDetails().GetReference(); 
			DetailsIt = Next;
		}
		FormatText = FText::Join(FText::FromString(", "), AdditionalContext);
	}

#if USE_LOCALIZED_STRUCTURED_LOG_FOR_FERRORMESSAGE
	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;

	FInlineLogTemplate Template(FormatText, TemplateOptions);
#else
	FString FormatString = FormatText.ToString();
	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;
	FInlineLogTemplate Template(*FormatString, TemplateOptions);
#endif
	TCbWriter<1024> Writer;

	SerializeDetailsForLog(Writer);
	FUtf8StringBuilderBase OutputMessage;

	return Template.FormatToText(Writer.Save());
#else
	FFormatNamedArguments Args;
	FTextFormatArgsPropertyExtractor PropertyExtractor(Args);
	ErrorDetails->GetErrorProperties(*this, PropertyExtractor);
	return FText::Format(ErrorDetails->GetErrorFormatString(*this), Args);
#endif
}


void FError::SerializeDetailsForLog(FCbWriter& Writer) const
{
	const IErrorDetails* DetailsIt = ErrorDetails.GetReference();
	while (DetailsIt != nullptr)
	{
		Writer.SetName(DetailsIt->GetErrorDetailsTypeNameForLog());
		DetailsIt->SerializeToCb(Writer, *this);

		const IErrorDetails* Next = DetailsIt->GetInnerErrorDetails().GetReference();
		if (Next == nullptr)
		{
			// the last one contains some special information we want to reference by name
			Writer.SetName(ANSITEXTVIEW("Root"));
			DetailsIt->SerializeToCb(Writer, *this);
		}
		DetailsIt = Next;
	}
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



class FAppendFormatStringDetails : public FDynamicErrorDetails
{
	DECLARE_FERROR_DETAILS(UnifiedError, FAppendFormatStringDetails);
public:
	FAppendFormatStringDetails() {}
	FAppendFormatStringDetails(FText&& InAppendFormatString, TRefCountPtr<const IErrorDetails> InInnerErrorDetails = nullptr) : FDynamicErrorDetails(InInnerErrorDetails)
	{
		AppendFormatString = MoveTemp(InAppendFormatString);
	}

private:
	FText AppendFormatString;


public:

	virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const override
	{
		Writer.BeginObject();
		SerializeBasicToCb(Writer, UTF8TEXTVIEW("AppendFormatString"), AppendFormatString);
		Writer.EndObject();
	}

	CORE_API virtual const FText GetErrorFormatString(const FError& Error) const override
	{
		const FText InnerFormatString = GetInnerErrorDetails()->GetErrorFormatString(Error);
		return FText::Join(FText::FromString(" "), InnerFormatString, AppendFormatString);
	}

	virtual bool ShouldIncludeInContextMessage() const { return false; }
};



void FError::AppendFormatString(FText&& InFormatString)
{
	TRefCountPtr<IErrorDetails> NewErrorDetails(new FAppendFormatStringDetails(MoveTemp(InFormatString)));
	PushErrorDetails(NewErrorDetails);
}


FAnsiString FStaticErrorDetails::GetErrorCodeString(const FError& Error) const
{
	return FAnsiString(ErrorName);
}

FAnsiString FStaticErrorDetails::GetModuleIdString(const FError& Error) const
{
	return FAnsiString(ModuleName);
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

#if USE_STRUCTURED_LOG_FOR_FERRORMESSAGE
	
	// what I have to do 
	TCbWriter<1024> InnerWriter;

	Error.SerializeDetailsForLog(InnerWriter);

	FText FormatText = FText::Join(FText::FromString(":"), NSLOCTEXT("UnifiedError", "DefaultLogPrepend", "{Root/ModuleIdString}.{Root/ErrorCodeString}"), Error.GetFormatErrorText());
#if USE_LOCALIZED_STRUCTURED_LOG_FOR_FERRORMESSAGE
	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;
	FInlineLogTemplate Template(FormatText, TemplateOptions);
#else
	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;
	FInlineLogTemplate Template(*FormatText.ToString(), TemplateOptions);
#endif
	FUtf8StringBuilderBase OutputMessage;


	FCbFieldIterator CbInnerIterator = InnerWriter.Save();

	Template.FormatTo(OutputMessage, CbInnerIterator);

	Writer.AddString(ANSITEXTVIEW("$text"), OutputMessage.ToString());

#else

	FCbWriterErrorPropertyExtractor ExtractToCbWriter(Writer);
	Error.GetErrorProperties(ExtractToCbWriter);


	// build a format string
	const FText StructuredLogFormatString = NSLOCTEXT("UnifiedError", "StructuredLogErrorMessage", "{ModuleIdString}.{ErrorCodeString}({ModuleId}.{ErrorCode}): ");
	FText ErrorFormatText = FText::Join(FText::FromString(TEXT("")), StructuredLogFormatString, Error.GetFormatErrorText());
	Writer.AddString(ANSITEXTVIEW("ErrorFormatString"), ErrorFormatText.ToString());

	// build up a formatted error string including some additional information about the error
	FFormatNamedArguments ErrorMessageArgs;
	FTextFormatArgsPropertyExtractor ExtractToFTextArgs(ErrorMessageArgs);
	Error.GetErrorProperties(ExtractToFTextArgs);
	Writer.AddString("$text", FText::Format(ErrorFormatText, MoveTemp(ErrorMessageArgs)).ToString());
#endif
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

const FText FDynamicErrorDetails::GetErrorFormatString(const FError & Error) const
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
/*


UE::UnifiedError::FAnyString FDynamicErrorDetails::GetErrorCodeString(const FError& Error) const
{
	if (InnerErrorDetails.IsValid())
	{
		return InnerErrorDetails->GetErrorCodeString(Error);
	}
	return UE::UnifiedError::FAnyString();
}

UE::UnifiedError::FAnyString FDynamicErrorDetails::GetModuleIdString(const FError& Error) const
{
	if (InnerErrorDetails.IsValid())
	{
		return InnerErrorDetails->GetModuleIdString(Error);
	}
	return UE::UnifiedError::FAnyString();
}*/


void FDynamicErrorDetails::SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails)
{
	InnerErrorDetails = InInnerErrorDetails;
}

// FStaticErrorDetails functions

FStaticErrorDetails::FStaticErrorDetails(const FAnsiStringView& InErrorName, const FAnsiStringView& InModuleName, const FText& InErrorFormatString) : ErrorName(InErrorName), ModuleName(InModuleName), ErrorFormatString(InErrorFormatString)
{
}



/*

UE::UnifiedError::FAnyString FStaticErrorDetails::GetErrorCodeString(const FError& Error) const
{
	UE::UnifiedError::FAnyString ReturnValue;
	ReturnValue.ReferenceString(ErrorName);
	return ReturnValue;
}

UE::UnifiedError::FAnyString FStaticErrorDetails::GetModuleIdString(const FError& Error) const
{
	UE::UnifiedError::FAnyString ReturnValue;
	ReturnValue.ReferenceString(ModuleName);
	return ReturnValue;
}*/

const FText FStaticErrorDetails::GetErrorFormatString(const FError& Error) const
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
	// TODO: daniel, switch to using structured logging output in the future instead of this
	return Error.GetErrorMessage().ToString();
}