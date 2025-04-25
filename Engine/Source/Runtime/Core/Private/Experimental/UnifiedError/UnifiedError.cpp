// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/UnifiedError/UnifiedError.h"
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
/*


UE::UnifiedError::FAnyString FError::GetErrorCodeString() const
{
	return ErrorDetails->GetErrorCodeString(*this);
}

UE::UnifiedError::FAnyString FError::GetModuleIdString() const
{
	return ErrorDetails->GetModuleIdString(*this);
}
*/


#define USE_STRUCTURED_LOG_FOR_FERRORMESSAGE 1



FText FError::GetErrorMessage(bool bIncludeContext) const
{
#if USE_STRUCTURED_LOG_FOR_FERRORMESSAGE
	FText FormatText = FText::Join(FText::FromString(":"), NSLOCTEXT("UnifiedError", "DefaultLogPrepend", "{Root/ModuleIdString}.{Root/ErrorCodeString}"), GetFormatErrorText());
	FString FormatString = FormatText.ToString();

	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;
	FLogTemplate* Template = UE::CreateLogTemplate(*FormatString, TemplateOptions);

	TCbWriter<1024> Writer;

	SerializeDetailsForLog(Writer);
	FUtf8StringBuilderBase OutputMessage;

	auto AppendFieldToMessage = [&TemplateOptions, &OutputMessage](FCbField& Field) {
			FCbObject Object = Field.AsObject();
			if (Object)
			{
				
				auto OutputContextHeader = [&OutputMessage, Field]() {
						OutputMessage.Append(UTF8TEXTVIEW(",("));
						OutputMessage.Append(Field.GetName());
						OutputMessage.Append(UTF8TEXTVIEW(","));
					};

				auto OutputContextFooter = [&OutputMessage]() {
						OutputMessage.Append(UTF8TEXTVIEW(")"));
					};
				


				FCbField FormatEntry = Object.Find(ANSITEXTVIEW("$format"));
				if (FormatEntry)
				{
					OutputContextHeader();
					FString ChildFormatString(FormatEntry.AsString());
					UE::FLogTemplate* ChildTemplate = UE::CreateLogTemplate(*ChildFormatString, TemplateOptions);
					FormatLogTo(OutputMessage, ChildTemplate, Object.CreateViewIterator());
					UE::DestroyLogTemplate(ChildTemplate);
					OutputContextFooter();
				}
				else
				{
					FCbField TextEntry = Object.Find(ANSITEXTVIEW("$text"));
					if (TextEntry)
					{
						OutputContextHeader();
						FUtf8String TextString(TextEntry.AsString());
						OutputMessage.Append(TextString);
						OutputContextFooter();
					}
				}
			}
			else
			{
				// todo, probably want to support some different types
				// OutputMessage.Append(UTF8TEXTVIEW(",UnsupportedCbObject"));
			}
		};

	FCbFieldIterator CbIterator = Writer.Save();

	FormatLogTo(OutputMessage,  Template, CbIterator); 

	// append the context if desired
	if (bIncludeContext)
	{
		for (FCbFieldIterator It = CbIterator; It; ++It)
		{
			AppendFieldToMessage(*It);
		}
	}
	UE::DestroyLogTemplate(Template);
	return FText::FromString(OutputMessage.ToString());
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
};



void FError::AppendFormatString(FText&& InFormatString)
{
	TRefCountPtr<IErrorDetails> NewErrorDetails(new FAppendFormatStringDetails(MoveTemp(InFormatString)));
	PushErrorDetails(NewErrorDetails);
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


	UE::FLogTemplateOptions TemplateOptions;
	TemplateOptions.bAllowSubObjectReferences = true;
	FText FormatText = FText::Join(FText::FromString(":"), NSLOCTEXT("UnifiedError", "DefaultLogPrepend", "{Root/ModuleIdString}.{Root/ErrorCodeString}"), Error.GetFormatErrorText());
	FLogTemplate* Template = UE::CreateLogTemplate(*FormatText.ToString(), TemplateOptions);

	FUtf8StringBuilderBase OutputMessage;


	FCbFieldIterator CbInnerIterator = InnerWriter.Save();

	FormatLogTo(OutputMessage, Template, CbInnerIterator);

	Writer.AddString(ANSITEXTVIEW("$text"), OutputMessage.ToString());
	// append all the child information into the log also
	for (FCbFieldViewIterator It = CbInnerIterator; It; ++It)
	{
		Writer.SetName(It->GetName());
		Writer.AddField(*It);
	}
	UE::DestroyLogTemplate(Template);





	/*
	// what I want to do
	Error.SerializeDetailsForLog(Writer);

	Writer.AddString(ANSITEXTVIEW("$text"), Error.GetFormatErrorText().ToString());
	*/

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



void FStaticErrorDetails::GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const
{
	OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCodeString"), ErrorName);
	OutProperties.AddProperty(UTF8TEXTVIEW("ModuleIdString"), ModuleName);
	OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
	OutProperties.AddProperty(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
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


void FStaticErrorDetails::SerializeToCb(FCbWriter& Writer, const FError& Error) const
{
	Writer.BeginObject();
	Writer.AddString(UTF8TEXTVIEW("$format"), UTF8TEXTVIEW("({ModuleIdString}.{ErrorCodeString})"));
	Writer.AddString(UTF8TEXTVIEW("$type"), UTF8TEXTVIEW("FStaticErrorDetails"));
	Writer.AddString(UTF8TEXTVIEW("ErrorCodeString"), ErrorName);
	Writer.AddString(UTF8TEXTVIEW("ModuleIdString"), ModuleName);
	Writer.AddInteger(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
	Writer.AddInteger(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
	Writer.EndObject();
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