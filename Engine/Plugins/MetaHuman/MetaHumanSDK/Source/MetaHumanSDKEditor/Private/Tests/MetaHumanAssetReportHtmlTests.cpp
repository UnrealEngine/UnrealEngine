// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanAssetReport.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanAssetReportHtmlEscapingTest, "MetaHumanSDK.AssetReport.Html.Escaping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanAssetReportHtmlEscapingTest::RunTest(const FString& Parameters)
{
	UMetaHumanAssetReport* Report = NewObject<UMetaHumanAssetReport>();
	Report->SetSilent(true);
	const FString Subject = TEXT("</title></h1><script>alert(1)</script> & \"' &lt;");
	const FString SanitizedSubject = TEXT("titleh1scriptalert1script   lt");
	const FString Message = TEXT("<img src=x onerror=alert(1)> & \"' &lt; WI_<AssetName>");
	const FString EscapedMessage = TEXT("&lt;img src=x onerror=alert(1)&gt; &amp; &quot;&#39; &amp;lt; WI_&lt;AssetName&gt;");
	Report->SetSubject(Subject);
	Report->AddError({FText::FromString(Message)});
	Report->AddWarning({FText::FromString(Message)});
	Report->AddInfo({FText::FromString(Message)});

	const FString Html = Report->GenerateHtmlReport();
	TestTrue(TEXT("Title is plain text"), Html.Contains(TEXT("<title>Report for ") + SanitizedSubject + TEXT("</title>")));
	TestTrue(TEXT("Heading is plain text"), Html.Contains(TEXT("<h1>Report for ") + SanitizedSubject + TEXT("</h1>")));
	for (const TCHAR* Severity : {TEXT("error"), TEXT("warning"), TEXT("info")})
	{
		TestTrue(FString::Printf(TEXT("%s messages are escaped once"), Severity),
			Html.Contains(FString::Printf(TEXT("<li class=\"%s\">%s</li>"), Severity, *EscapedMessage)));
	}
	TestFalse(TEXT("No injected script element"), Html.Contains(TEXT("<script>")));
	TestFalse(TEXT("No injected image element"), Html.Contains(TEXT("<img")));
	TestEqual(TEXT("Generating twice does not double escape"), Report->GenerateHtmlReport(), Html);
	TestEqual(TEXT("Subject data is not mutated"), Report->Subject, Subject);
	TestEqual(TEXT("Message data is not mutated"), Report->Errors[0].Message.ToString(), Message);
	TestTrue(TEXT("Raw report keeps original text"), Report->GenerateRawReport().Contains(Message));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanAssetReportHtmlNamesTest, "MetaHumanSDK.AssetReport.Html.Names",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanAssetReportHtmlNamesTest::RunTest(const FString& Parameters)
{
	UMetaHumanAssetReport* Report = NewObject<UMetaHumanAssetReport>();
	Report->SetSilent(true);
	struct FNameCase
	{
		const TCHAR* Input;
		const TCHAR* Expected;
	};
	const FNameCase Cases[] = {
		{TEXT("Ada_01 - Outfit.uasset"), TEXT("Ada_01 - Outfit.uasset")},
		{TEXT("MetaHuman \u00e9\u4eba42"), TEXT("MetaHuman \u00e9\u4eba42")},
		{TEXT("Ada\U00010400"), TEXT("Ada\U00010400")},
		{TEXT("http://Ada"), TEXT("Ada")},
		{TEXT("https://Ada"), TEXT("Ada")},
		{TEXT("HtTpS://Ada_01"), TEXT("Ada_01")},
		{TEXT("HTTP://Ada"), TEXT("Ada")},
		{TEXT("https://example.com/Outfit?x=1&y=2"), TEXT("example.comOutfitx1y2")},
		{TEXT("Ada&<\"'>:;!?/\\|*()[]{}=+#%@,$`~^Outfit"), TEXT("AdaOutfit")},
		{TEXT("Ada\t\r\n\x7f"), TEXT("Ada")},
		{TEXT("Ada\u202eOutfit"), TEXT("AdaOutfit")},
		{TEXT("&lt;Ada&gt;"), TEXT("ltAdagt")},
		{TEXT("javascript:alert(1)"), TEXT("javascriptalert1")},
		{TEXT("file:///C:/Temp/Ada.uasset"), TEXT("fileCTempAda.uasset")},
		{TEXT("prefixhttps://Ada"), TEXT("prefixhttpsAda")},
		{TEXT("https://"), TEXT("")},
		{TEXT("http://"), TEXT("")},
		{TEXT("&<\"'/>"), TEXT("")},
		{TEXT(""), TEXT("")}
	};
	for (const FNameCase& Case : Cases)
	{
		Report->Infos.Reset();
		Report->SetSubject(Case.Input);
		Report->AddInfo({FText::FromString(TEXT("Message")), nullptr, Case.Input});
		const FString OriginalJson = Report->GenerateJsonReport();
		const FString Html = Report->GenerateHtmlReport();
		const FString ExpectedName(Case.Expected);
		TestTrue(TEXT("Subject uses the plain-name grammar"),
			Html.Contains(TEXT("<title>Report for ") + ExpectedName + TEXT("</title>")));
		TestTrue(TEXT("Heading uses the same sanitized name"),
			Html.Contains(TEXT("<h1>Report for ") + ExpectedName + TEXT("</h1>")));
		const FString ExpectedItem = ExpectedName.IsEmpty() ? TEXT("Message") : TEXT("Message (") + ExpectedName + TEXT(")");
		TestTrue(TEXT("Source is plain text, omitted if sanitization removes everything"),
			Html.Contains(TEXT("<li class=\"info\">") + ExpectedItem + TEXT("</li>")));
		TestFalse(TEXT("Names never become HTML anchors"), Html.Contains(TEXT("<a ")));
		TestFalse(TEXT("Names never become href attributes"), Html.Contains(TEXT("href=")));
		TestFalse(TEXT("Name sanitization does not emit entities"), Html.Contains(TEXT("&")));
		TestEqual(TEXT("Stored subject is unchanged"), Report->Subject, FString(Case.Input));
		TestEqual(TEXT("Stored source is unchanged"), Report->Infos[0].SourceItem, FString(Case.Input));
		TestEqual(TEXT("JSON data is unchanged"), Report->GenerateJsonReport(), OriginalJson);
		TestTrue(TEXT("Raw report retains original subject"),
			Report->GenerateRawReport().Contains(TEXT("Subject: ") + FString(Case.Input) + TEXT("\n")));
	}

	FString EmbeddedControl(TEXT("Ada"));
	EmbeddedControl.AppendChar(TCHAR(0));
	EmbeddedControl.Append(TEXT("Outfit"));
	Report->Infos.Reset();
	Report->SetSubject(EmbeddedControl);
	Report->AddInfo({FText::FromString(TEXT("Message")), nullptr, EmbeddedControl});
	const FString ControlHtml = Report->GenerateHtmlReport();
	TestTrue(TEXT("Embedded NUL is removed without truncation"), ControlHtml.Contains(TEXT("<title>Report for AdaOutfit</title>")));
	TestTrue(TEXT("Source iteration continues after embedded NUL"), ControlHtml.Contains(TEXT("Message (AdaOutfit)</li>")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanAssetReportHtmlNormalReportTest, "MetaHumanSDK.AssetReport.Html.NormalReport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMetaHumanAssetReportHtmlNormalReportTest::RunTest(const FString& Parameters)
{
	UMetaHumanAssetReport* Report = NewObject<UMetaHumanAssetReport>();
	Report->SetSilent(true);
	Report->SetSubject(TEXT("MetaHuman \u00e9\u4eba"));
	const FString EmptyHtml = Report->GenerateHtmlReport();
	TestTrue(TEXT("Empty success message is retained"), EmptyHtml.Contains(TEXT("<h2>Operation succeeded with no messages</h2>")));
	TestTrue(TEXT("Unicode subject is retained"), EmptyHtml.Contains(TEXT("<h1>Report for MetaHuman \u00e9\u4eba</h1>")));
	TestTrue(TEXT("CSP precedes all report data"), EmptyHtml.Contains(
		TEXT("<head>\n<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">\n<title>")));
	TestTrue(TEXT("Existing styles remain present"), EmptyHtml.Contains(TEXT("li.warning::marker { color: #FFB800FF; }")));

	Report->AddError({FText::FromString(TEXT("Error message"))});
	Report->AddWarning({FText::FromString(TEXT("Warning message"))});
	Report->AddInfo({FText::FromString(TEXT("Info message"))});
	const FString Html = Report->GenerateHtmlReport();
	TestTrue(TEXT("Errors section is retained"), Html.Contains(TEXT("<h2>Errors</h2>\n<ul>\n<li class=\"error\">Error message</li>")));
	TestTrue(TEXT("Warnings section is retained"), Html.Contains(TEXT("<h2>Warnings</h2>\n<ul>\n<li class=\"warning\">Warning message</li>")));
	TestTrue(TEXT("Infos section is retained"), Html.Contains(TEXT("<h2>Infos</h2>\n<ul>\n<li class=\"info\">Info message</li>")));
	TestFalse(TEXT("Populated report does not show empty success message"), Html.Contains(TEXT("Operation succeeded with no messages")));
	TestTrue(TEXT("Document is closed"), Html.EndsWith(TEXT("</div>\n</body>\n</html>\n")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
