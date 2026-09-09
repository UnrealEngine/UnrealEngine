// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "CapabilityMarkdownParser.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AgentPluginToolset::Tests
{
	const auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority;

BEGIN_DEFINE_SPEC(FCapabilityMarkdownParserSpec, "AIAssistant.Toolsets.AgentPluginToolset.CapabilityMarkdownParser", TestFlags)
END_DEFINE_SPEC(FCapabilityMarkdownParserSpec)

void FCapabilityMarkdownParserSpec::Define()
{
	It("Parses plain, quoted, literal, and folded fields.", [this]()
	{
		UE::AgentPluginToolset::Private::FCapabilityMarkdownFile Parsed;
		TestTrue(TEXT("Plain fields parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\nname: plain-name\ndescription: A plain description.\n---\nBody"), Parsed));
		TestEqual(TEXT("Plain name"), Parsed.Fields.FindRef(TEXT("name")), FString(TEXT("plain-name")));
		TestEqual(TEXT("Plain description"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("A plain description.")));
		TestTrue(TEXT("Quoted fields parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\nname: \"quoted-name\"\ndescription: 'A quoted description.'\n---\nBody"), Parsed));
		TestEqual(TEXT("Quoted name"), Parsed.Fields.FindRef(TEXT("name")), FString(TEXT("quoted-name")));
		TestEqual(TEXT("Quoted description"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("A quoted description.")));
		TestTrue(TEXT("Literal field parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: |\n  First line.\n  Second line.\n---\nBody"), Parsed));
		TestEqual(TEXT("Literal description"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\nSecond line.\n")));
		TestTrue(TEXT("Folded field parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: >\n  First part\n  second part.\n---\nBody"), Parsed));
		TestEqual(TEXT("Folded description"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First part second part.\n")));
		TestTrue(TEXT("More-indented folded field parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: >\n  First line.\n    Indented detail.\n  Last line.\n---\nBody"), Parsed));
		TestEqual(TEXT("More-indented folded lines preserve breaks"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\n  Indented detail.\nLast line.\n")));
		TestTrue(TEXT("Blank line after more-indented folded text parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: >\n  First line.\n    Indented detail.\n\n  Last line.\n---\nBody"), Parsed));
		TestEqual(TEXT("Blank line after more-indented text preserves both breaks"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\n  Indented detail.\n\nLast line.\n")));
	});

	It("Parses comments and block chomping indicators.", [this]()
	{
		UE::AgentPluginToolset::Private::FCapabilityMarkdownFile Parsed;
		TestTrue(TEXT("Commented scalar parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\nname: visible # hidden\ndescription: value\n---\nBody"), Parsed));
		TestEqual(TEXT("Plain scalar comment removed"), Parsed.Fields.FindRef(TEXT("name")), FString(TEXT("visible")));
		TestTrue(TEXT("Commented quoted scalars parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\nname: \"quoted\" # hidden\ndescription: 'quoted description' # hidden\n---\nBody"), Parsed));
		TestEqual(TEXT("Double-quoted scalar comment removed"), Parsed.Fields.FindRef(TEXT("name")), FString(TEXT("quoted")));
		TestEqual(TEXT("Single-quoted scalar comment removed"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("quoted description")));
		TestTrue(TEXT("Commented continued scalar parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: first\n  second # hidden\n---\nBody"), Parsed));
		TestEqual(TEXT("Continued scalar comment removed"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("first second")));
		TestTrue(TEXT("Comment-only continued scalar parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: first\n  # hidden\n  second\n---\nBody"), Parsed));
		TestEqual(TEXT("Comment-only continued line removed"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("first second")));
		TestTrue(TEXT("Commented continued quoted scalars parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\nname: \"first\n  second # visible\" # hidden\ndescription: 'third\n  fourth # visible' # hidden\n---\nBody"), Parsed));
		TestEqual(TEXT("Double-quoted continued scalar content preserved"), Parsed.Fields.FindRef(TEXT("name")), FString(TEXT("first second # visible")));
		TestEqual(TEXT("Single-quoted continued scalar content preserved"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("third fourth # visible")));
		TestTrue(TEXT("Commented block parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: | # comment-with-hyphen\n  First line.\n---\nBody"), Parsed));
		TestEqual(TEXT("Comment hyphen does not strip"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\n")));
		TestTrue(TEXT("Tab-commented block parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: |-\t# comment\n  First line.\n---\nBody"), Parsed));
		TestEqual(TEXT("Tab comment recognized"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.")));
		TestTrue(TEXT("Keep block parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: |+\n  First line.\n  \n  \n---\nBody"), Parsed));
		TestEqual(TEXT("Keep preserves trailing line endings"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\n\n\n")));
		TestTrue(TEXT("Folded keep block parsed"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: >+\n  First line.\n    Indented detail.\n  \n---\nBody"), Parsed));
		TestEqual(TEXT("Folded keep preserves trailing line endings"), Parsed.Fields.FindRef(TEXT("description")), FString(TEXT("First line.\n  Indented detail.\n\n")));
	});

	It("Rejects invalid block scalar headers.", [this]()
	{
		UE::AgentPluginToolset::Private::FCapabilityMarkdownFile Parsed;
		TestFalse(TEXT("Inline content rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: | inline content\n  Hidden line.\n---\nBody"), Parsed));
		TestFalse(TEXT("Duplicate chomping indicator rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: |+-\n  Hidden line.\n---\nBody"), Parsed));
		TestFalse(TEXT("Literal indentation indicator rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: |2\n    Indented line.\n---\nBody"), Parsed));
		TestFalse(TEXT("Folded indentation indicator rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: >2\n    Indented line.\n---\nBody"), Parsed));
		TestFalse(TEXT("Unsupported double-quoted escape rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: \"Invalid \\q escape.\"\n---\nBody"), Parsed));
		TestFalse(TEXT("Unescaped internal double quote rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: \"Invalid \"quoted\" text.\"\n---\nBody"), Parsed));
		TestFalse(TEXT("Unescaped internal single quote rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: 'Invalid 'quoted' text.'\n---\nBody"), Parsed));
		TestFalse(TEXT("Duplicate field rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: First.\ndescription: Second.\n---\nBody"), Parsed));
		TestFalse(TEXT("Malformed top-level line rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: Valid description.\nmalformed line\n---\nBody"), Parsed));
	});

	It("Rejects YAML collections, aliases, anchors, and tags.", [this]()
	{
		UE::AgentPluginToolset::Private::FCapabilityMarkdownFile Parsed;
		TestFalse(TEXT("Flow sequence rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: [first, second]\n---\nBody"), Parsed));
		TestFalse(TEXT("Flow mapping rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: {name: value}\n---\nBody"), Parsed));
		TestFalse(TEXT("Alias rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: *shared\n---\nBody"), Parsed));
		TestFalse(TEXT("Anchor rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: &shared value\n---\nBody"), Parsed));
		TestFalse(TEXT("Tag rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription: !text value\n---\nBody"), Parsed));
		TestFalse(TEXT("Block sequence rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription:\n  - first\n  - second\n---\nBody"), Parsed));
		TestFalse(TEXT("Block mapping rejected"), UE::AgentPluginToolset::Private::TryParseCapabilityMarkdown(TEXT("---\ndescription:\n  key: value\n---\nBody"), Parsed));
	});
}

}

#endif
