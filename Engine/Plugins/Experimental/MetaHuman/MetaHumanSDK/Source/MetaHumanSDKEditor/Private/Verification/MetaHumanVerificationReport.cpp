// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/MetaHumanVerificationReport.h"

#include "JsonObjectConverter.h"

void UMetaHumanVerificationReport::SetSubject(const FString& InSubject)
{
	Subject = InSubject;
}

void UMetaHumanVerificationReport::AddInfo(const FText& Message)
{
	Infos.Add(Message);
}

void UMetaHumanVerificationReport::AddWarning(const FText& Message)
{
	Warnings.Add(Message);
}

void UMetaHumanVerificationReport::AddError(const FText& Message)
{
	Errors.Add(Message);
}

FString UMetaHumanVerificationReport::GenerateHtmlReport() const
{
	TStringBuilder<1024> HtmlReport;
	HtmlReport << TEXT("<html>\n")
		<< TEXT("<head>\n")
		<< TEXT("<title>MetaHuman Verification Report for ") << Subject << TEXT("</title>\n")
		<< TEXT("<style>\n")
		<< TEXT("li.info { color: blue; }\n")
		<< TEXT("li.warning { color: orange; }\n")
		<< TEXT("li.error { color: red; }\n")
		<< TEXT("</style>\n")
		<< TEXT("</head>\n")
		<< TEXT("<body>\n")
		<< TEXT("<h1>MetaHuman Verification Report for ") << Subject << TEXT("</h1>\n")
		<< TEXT("<ul>\n");
	for (const FText& Error : Errors)
	{
		HtmlReport << TEXT("<li class=\"error\">") << Error.ToString() << TEXT("</li>\n");
	}
	for (const FText& Warning : Warnings)
	{
		HtmlReport << TEXT("<li class=\"warning\">") << Warning.ToString() << TEXT("</li>\n");
	}
	for (const FText& Info : Infos)
	{
		HtmlReport << TEXT("<li class=\"info\">") << Info.ToString() << TEXT("</li>\n");
	}
	HtmlReport << TEXT("</ul>\n")
		<< TEXT("</body>\n")
		<< TEXT("</html>\n");
	return HtmlReport.ToString();
}

FString UMetaHumanVerificationReport::GenerateJsonReport() const
{
	FString JsonReport;
	FJsonObjectConverter::UStructToJsonObjectString(StaticClass(), this, JsonReport);
	return JsonReport;
}

FString UMetaHumanVerificationReport::GenerateRawReport() const
{
	TStringBuilder<1024> RawReport;
	RawReport << TEXT("Subject: ") << Subject << TEXT("\n");
	for (const FText& Error : Errors)
	{
		RawReport << TEXT("Error: ") << Error.ToString() << TEXT("\n");
	}
	for (const FText& Warning : Warnings)
	{
		RawReport << TEXT("Warning: ") << Warning.ToString() << TEXT("\n");
	}
	for (const FText& Info : Infos)
	{
		RawReport << TEXT("Info: ") << Info.ToString() << TEXT("\n");
	}
	return RawReport.ToString();
}

EMetaHumanVerificationResult UMetaHumanVerificationReport::GetReportResult() const
{
	return Errors.Num() ? EMetaHumanVerificationResult::Fail : EMetaHumanVerificationResult::Pass;
}

bool UMetaHumanVerificationReport::HasWarnings() const
{
	return (Errors.Num() + Warnings.Num()) != 0;
}
