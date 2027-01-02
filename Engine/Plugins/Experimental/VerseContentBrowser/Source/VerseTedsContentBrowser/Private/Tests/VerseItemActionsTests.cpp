// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "VerseAssetActions.h"
#include "VerseAssetUtils.h"
#include "VerseCodeActions.h"
#include "VerseFileUtils.h"
#include "VerseItemActions.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "ISourceControlModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "VerseCodeModel.h"

BEGIN_DEFINE_SPEC(FVerseItemActionsSpec, "VEI.VerseContentBrowser.ItemActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseItemActionsSpec)

void FVerseItemActionsSpec::Define()
{
	using namespace VerseContentBrowser;

	Describe("RewriteVerseFullNames", [this]()
	{
		It("RewritesThePathFormsOfThePath", [this]()
		{
			const FString Text =
				TEXT("using { /MyGame/Props }\n")
				TEXT("A := /myGame/Props/Rock{}\n")
				TEXT("B := /MyGame/Props/Rock/Inner{}\n");
			const FString Expected =
				TEXT("using { /MyGame/Props }\n")
				TEXT("A := /myGame/Props/Stone{}\n")
				TEXT("B := /MyGame/Props/Stone/Inner{}\n");
			TestEqualSensitive(TEXT("The domain in any case keeps its case, and a path below the item follows it"),
				RewriteVerseFullNames(Text, TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }), Expected);
		});

		It("KeepsTheNamesOfOtherPaths", [this]()
		{
			const FString Text =
				TEXT("B := /MyGame/Props/RockPile{}\n")
				TEXT("C := /MyGame/props/Rock{}\n")
				TEXT("E := Rock{}\n")
				TEXT("F := \"/MyGame/Props/Rock\"\n");
			TestEqualSensitive(TEXT("A longer name, a level in another case, a bare name and a string stay"),
				RewriteVerseFullNames(Text, TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }), Text);
		});

		It("RewritesTheQualifiedForm", [this]()
		{
			TestEqualSensitive(TEXT("A rename keeps the module"),
				RewriteVerseFullNames(TEXT("A := (/MyGame/Props:)Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("A := (/MyGame/Props:)Stone{}\n")));
			TestEqualSensitive(TEXT("A move changes the module"),
				RewriteVerseFullNames(TEXT("A := (/MyGame/Props:)Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Things/Rock") }),
				FString(TEXT("A := (/MyGame/Things:)Rock{}\n")));
			TestEqualSensitive(TEXT("A module rename changes the path in the parentheses"),
				RewriteVerseFullNames(TEXT("A := (/MyGame/Props:)Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props"), .NewVersePath = TEXT("/MyGame/Things"), .bIsModule = true }),
				FString(TEXT("A := (/MyGame/Things:)Rock{}\n")));
		});

		It("RewritesADottedNameOnlyWhereItsFirstLevelResolves", [this]()
		{
			const FString Text = TEXT("D := Props.Rock{}\n");
			TestEqualSensitive(TEXT("A file outside the module of Props, with no using of it, keeps the name"),
				RewriteVerseFullNames(Text, TEXT("/Other/Place"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }), Text);
			TestEqualSensitive(TEXT("A using of the module rewrites it"),
				RewriteVerseFullNames(TEXT("using { /MyGame }\n") + Text, TEXT("/Other/Place"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("using { /MyGame }\nD := Props.Stone{}\n")));
			const FString InlineUsingText = TEXT("Inner := module:\n    using { /MyGame }\nD := Props.Rock{}\n");
			TestEqualSensitive(TEXT("A using of an inline module does not count for the file"),
				RewriteVerseFullNames(InlineUsingText, TEXT("/Other/Place"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }), InlineUsingText);
		});

		It("RewritesTheQualifiedFormWithAShorterModule", [this]()
		{
			TestEqualSensitive(TEXT("The new path takes the qualified form of its last level"),
				RewriteVerseFullNames(TEXT("A := (/MyGame:)Props.Rock{}\n"), TEXT("/Other/Place"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Things/Rock") }),
				FString(TEXT("A := (/MyGame/Things:)Rock{}\n")));
		});

		It("RewritesADottedNameOfAnotherDomainAsTheQualifiedForm", [this]()
		{
			TestEqualSensitive(TEXT("A dotted name cannot name another domain"),
				RewriteVerseFullNames(TEXT("D := Props.Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/Extra/Things/Rock") }),
				FString(TEXT("D := (/Extra/Things:)Rock{}\n")));
		});

		It("RewritesADottedNameOfAUsingWhichTheNewPathLeavesAsTheQualifiedForm", [this]()
		{
			TestEqualSensitive(TEXT("The using of /MyGame/A does not reach /MyGame/B"),
				RewriteVerseFullNames(TEXT("using { /MyGame/A }\nX := C.Rock{}\n"), TEXT("/Other/Place"), { .OldVersePath = TEXT("/MyGame/A/C/Rock"), .NewVersePath = TEXT("/MyGame/B/Rock") }),
				FString(TEXT("using { /MyGame/A }\nX := (/MyGame/B:)Rock{}\n")));
		});

		It("RewritesTheCodeOfAStringInterpolationOnly", [this]()
		{
			TestEqualSensitive(TEXT("The text of the string stays, and the code in braces changes"),
				RewriteVerseFullNames(TEXT("A := \"Props.Rock {Props.Rock.Name}\"\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Things/Rock") }),
				FString(TEXT("A := \"Props.Rock {Things.Rock.Name}\"\n")));
		});

		It("Keeps the text of a comment and rewrites the code after it", [this]()
		{
			TestEqualSensitive(TEXT("A quote in a block comment starts no string"),
				RewriteVerseFullNames(TEXT("<# \" /MyGame/Props/Rock #> A := /MyGame/Props/Rock{}\n"), TEXT("/MyGame/Uses"),
					{ .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("<# \" /MyGame/Props/Rock #> A := /MyGame/Props/Stone{}\n")));
			TestEqualSensitive(TEXT("The indented lines of a comment <#> stay"),
				RewriteVerseFullNames(TEXT("<#> generated note\n    /MyGame/Props/Rock\n\n    more text\nA := /MyGame/Props/Rock{}\n"), TEXT("/MyGame/Uses"),
					{ .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("<#> generated note\n    /MyGame/Props/Rock\n\n    more text\nA := /MyGame/Props/Stone{}\n")));
		});

		It("Rewrites the code after a string which ends with a backslash", [this]()
		{
			const FVersePathChange Change{ .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") };
			TestEqualSensitive(TEXT("A string which ends with an escaped backslash ends at its quote"),
				RewriteVerseFullNames(TEXT("A := \"\\\\\"; B := /MyGame/Props/Rock{}\n"), TEXT("/MyGame/Uses"), Change),
				FString(TEXT("A := \"\\\\\"; B := /MyGame/Props/Stone{}\n")));
		});

		It("Rewrites the dotted names of the items of a module", [this]()
		{
			const FString Text = TEXT("A := Props.Rock{}\nB := Props{}\nC := Game.Props.Rock{}\n");
			TestEqualSensitive(TEXT("A module of one level changes before the name of its item, and its bare name stays"),
				RewriteVerseFullNames(Text, TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props"), .NewVersePath = TEXT("/MyGame/Things"), .bIsModule = true }),
				FString(TEXT("A := Things.Rock{}\nB := Props{}\nC := Game.Props.Rock{}\n")));
			TestEqualSensitive(TEXT("A module moved below another module takes its new levels"),
				RewriteVerseFullNames(TEXT("A := Props.Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props"), .NewVersePath = TEXT("/MyGame/Game/Props"), .bIsModule = true }),
				FString(TEXT("A := Game.Props.Rock{}\n")));
			TestEqualSensitive(TEXT("A module moved to another domain takes the qualified form"),
				RewriteVerseFullNames(TEXT("A := Props.Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props"), .NewVersePath = TEXT("/Extra/Props"), .bIsModule = true }),
				FString(TEXT("A := (/Extra:)Props.Rock{}\n")));
			TestEqualSensitive(TEXT("A class keeps the uses of its name before a dot"),
				RewriteVerseFullNames(TEXT("A := Rock.Size\n"), TEXT("/MyGame/Props"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("A := Rock.Size\n")));
		});

		It("Opens no string at a quote in a character literal", [this]()
		{
			TestEqualSensitive(TEXT("The code after a character literal of a quote is code"),
				RewriteVerseFullNames(TEXT("A := '\"'; B := /MyGame/Props/Rock{}\n"), TEXT("/MyGame/Uses"), { .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") }),
				FString(TEXT("A := '\"'; B := /MyGame/Props/Stone{}\n")));
		});
	});

	Describe("VerseDeclarations", [this]()
	{
		const FString SampleFileText =
			TEXT("using { /Verse.org/Simulation }\n")
			TEXT("\n")
			TEXT("enemy<public> := class(base):\n")
			TEXT("    Health:int = 0\n")
			TEXT("#   Armor:int = 0\n")
			TEXT("    Speed:int = 0\n")
			TEXT("\n")
			TEXT("Enemy := class:\n")
			TEXT("    Size:int = 0\n")
			TEXT("\n")
			TEXT("Inline := module:\n")
			TEXT("    thing := class:\n")
			TEXT("        A:int = 0\n");

		It("Finds the declaration of its name with its case", [this, SampleFileText]()
		{
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(SampleFileText, { TEXT("enemy") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The class enemy, beside the class Enemy"), Block.IsSet()))
			{
				return;
			}
			TestTrue(TEXT("The block of the class enemy"), FStringView(SampleFileText).Mid(Block->Start, Block->End - Block->Start).StartsWith(TEXT("enemy<public> := class(base):\n")));
		});

		It("Renames the declaration of its name, also after an attribute on its line", [this, SampleFileText]()
		{
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(SampleFileText, { TEXT("enemy") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The class enemy, beside the class Enemy"), Block.IsSet()))
			{
				return;
			}
			TestEqualSensitive(TEXT("Takes the new name and keeps the class Enemy"), RenameVerseDeclaration(SampleFileText, Block.GetValue(), TEXT("foe")),
				SampleFileText.Replace(TEXT("enemy<public>"), TEXT("foe<public>"), ESearchCase::CaseSensitive));
			const FString AttributeText = TEXT("@editable stone := class{}\n");
			const TOptional<FVerseDeclarationBlock> AttributeBlock = FindVerseDeclaration(AttributeText, { TEXT("stone") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class stone after its attribute"), AttributeBlock.IsSet()))
			{
				TestEqualSensitive(TEXT("Keeps the attribute"), RenameVerseDeclaration(AttributeText, AttributeBlock.GetValue(), TEXT("rock")), FString(TEXT("@editable rock := class{}\n")));
			}
		});

		It("FindsNoDeclarationOfAnotherName", [this, SampleFileText]()
		{
			const FVerseDeclarationSearch Search = SearchVerseDeclaration(SampleFileText, { TEXT("missing") }, EVerseDeclarationKind::Definition);
			TestFalse(TEXT("No declaration of another name"), Search.bIsDeclared);
			TestFalse(TEXT("No block of another name"), Search.Block.IsSet());
		});

		It("TakesTheBodyPastACommentAtTheStartOfALine", [this, SampleFileText]()
		{
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(SampleFileText, { TEXT("enemy") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The class enemy"), Block.IsSet()))
			{
				return;
			}
			TestTrue(TEXT("The block ends after the last member"), FStringView(SampleFileText).Mid(Block->Start, Block->End - Block->Start).EndsWith(TEXT("    Speed:int = 0\n")));
		});

		It("TakesTheBlockOfADeclarationInAnInlineModule", [this, SampleFileText]()
		{
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(SampleFileText, { TEXT("Inline"), TEXT("thing") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The class in the module"), Block.IsSet()))
			{
				return;
			}
			TestEqualSensitive(TEXT("The block of the class in the module"), FString(FStringView(SampleFileText).Mid(Block->Start, Block->End - Block->Start)),
				FString(TEXT("    thing := class:\n        A:int = 0\n")));
		});

		It("LeavesAnEmptyScopeInBracesAfterTheRemoveOfItsLastBlock", [this, SampleFileText]()
		{
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(SampleFileText, { TEXT("Inline"), TEXT("thing") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The class in the module"), Block.IsSet()))
			{
				return;
			}
			const FString Rest = RemoveVerseBlock(SampleFileText, Block.GetValue());
			TestEqualSensitive(TEXT("The file loses the block, and the module keeps an empty body in braces"), Rest,
				SampleFileText.Replace(TEXT("Inline := module:\n    thing := class:\n        A:int = 0\n"), TEXT("Inline := module{}\n"), ESearchCase::CaseSensitive));
		});

		It("FindsNoDefinitionInUsingLinesAndComments", [this, SampleFileText]()
		{
			TestFalse(TEXT("A file with a class holds a definition"), HoldsNoVerseDefinition(SampleFileText));
			TestTrue(TEXT("A file of using lines and comments holds none"),
				HoldsNoVerseDefinition(TEXT("using { /Verse.org/Simulation }\n# A comment\n<# A block\nof text #>\n<#>\n    Indented text\n\n")));
		});

		It("SkipsTheBlockCommentsInABody", [this]()
		{
			const FString BlockText = TEXT("rock := class:\n    A:int = 0\n<#\nold code\n#>\n    B:int = 0\n\nstone := class:\n    C:int = 0\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block holds the members on both sides of the comment"), FString(FStringView(BlockText).Mid(Block->Start, Block->End - Block->Start)),
					FString(TEXT("rock := class:\n    A:int = 0\n<#\nold code\n#>\n    B:int = 0\n")));
			}
			const FString IndentedText = TEXT("<#>\n    note := class:\nreal := class:\n    D:int = 0\n");
			TestTrue(TEXT("The indented comment <#> leaves the indent of the file to the code"), FindVerseDeclaration(IndentedText, { TEXT("real") }, EVerseDeclarationKind::Definition).IsSet());
			TestFalse(TEXT("And declares nothing"), FindVerseDeclaration(IndentedText, { TEXT("note") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Takes the body of a string with a comment mark as code", [this]()
		{
			const FString BlockText = TEXT("rock := class:\n    Tag:string = \"<# #\"\n    B:int = 0\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block ends after the member below the string"), FString(FStringView(BlockText).Mid(Block->Start, Block->End - Block->Start)), BlockText);
			}
		});

		It("Takes the body in braces of a definition", [this]()
		{
			const FString BlockText = TEXT("using { /Verse.org/Simulation }\n\nrock := class{}\nstone<public> := class(base) {\n    Note:string = \"}\"\n    A:int = 0\n} # The end\npebble := class:\n    B:int = 0\n");
			const TOptional<FVerseDeclarationBlock> Rock = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock on one line"), Rock.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock is its line"), FString(FStringView(BlockText).Mid(Rock->Start, Rock->End - Rock->Start)), FString(TEXT("rock := class{}\n")));
			}
			const TOptional<FVerseDeclarationBlock> Stone = FindVerseDeclaration(BlockText, { TEXT("stone") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class stone on several lines"), Stone.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of stone ends at its closing brace, past the brace of a string"), RemoveVerseBlock(BlockText, Stone.GetValue()),
					FString(TEXT("using { /Verse.org/Simulation }\n\nrock := class{}\npebble := class:\n    B:int = 0\n")));
			}
		});

		It("Takes the body in braces past a character literal in the interpolation of a string", [this]()
		{
			const FString BlockText = TEXT("stone := class{\n    Note:string = \"a{F('}', \"}\")}b\"\n}\npebble := class{}\n");
			const TOptional<FVerseDeclarationBlock> Stone = FindVerseDeclaration(BlockText, { TEXT("stone") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class stone"), Stone.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of stone ends at its closing brace"), RemoveVerseBlock(BlockText, Stone.GetValue()), FString(TEXT("pebble := class{}\n")));
			}
		});

		It("Finds the declaration of a parametric class", [this]()
		{
			TestTrue(TEXT("A class with parameters"), FindVerseDeclaration(TEXT("box<public>(t:type) := class:\n    Value:t\n"), { TEXT("box") }, EVerseDeclarationKind::Definition).IsSet());
			TestTrue(TEXT("A class with a parameter type in parentheses"),
				FindVerseDeclaration(TEXT("sorted_box<public>(t:subtype(comparable)) := class:\n    Value:t\n"), { TEXT("sorted_box") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Finds the code below a comment marker with text", [this]()
		{
			TestTrue(TEXT("A definition after a <#> comment with text"), FindVerseDeclaration(TEXT("<#> generated note\n    text\nreal := class:\n    D:int = 0\n"), { TEXT("real") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Finds no body in braces with code after its closing brace", [this]()
		{
			TestFalse(TEXT("A second definition after the brace"), FindVerseDeclaration(TEXT("rock := class{} stone := class{}\n"), { TEXT("rock") }, EVerseDeclarationKind::Definition).IsSet());
			TestFalse(TEXT("A brace with no closing brace"), FindVerseDeclaration(TEXT("rock := class{\n    A:int = 0\n"), { TEXT("rock") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Takes the indented comment of a body in braces as a comment", [this]()
		{
			const FString BlockText = TEXT("rock := class {\n    <#> A note with a { brace\n        and its text\n    A:int = 0\n}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock ends at its closing brace"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Takes the block comment which the last line of a body opens", [this]()
		{
			const FString BlockText = TEXT("rock := class:\n    A:int = 0 <# an old\nnote #>\n\nstone := class:\n    B:int = 0\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The remove leaves no end of the comment"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class:\n    B:int = 0\n")));
			}
		});

		It("Finds no block with code after the end of the block comment of its last line", [this]()
		{
			TestFalse(TEXT("The class stone after the end of the comment"), FindVerseDeclaration(TEXT("rock := class:\n    A:int = 0 <# an old\nnote #> stone := class{}\n"), { TEXT("rock") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Finds a declaration with a block comment after its colon", [this]()
		{
			TestTrue(TEXT("The class thing"), FindVerseDeclaration(TEXT("thing := class: <# note #>\n    A:int = 0\n"), { TEXT("thing") }, EVerseDeclarationKind::Definition).IsSet());
			const FString BlockText = TEXT("rock := class <# a { brace #> {}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock with a comment before its brace"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock ends at its closing brace"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Finds no declaration which starts inside a block comment", [this]()
		{
			const FString BlockText = TEXT("<# an old\nrock := class{} #> stone := class{}\n");
			TestFalse(TEXT("The class rock inside the comment"), FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition).IsSet());
			TestFalse(TEXT("The class stone after the end of the comment"), FindVerseDeclaration(BlockText, { TEXT("stone") }, EVerseDeclarationKind::Definition).IsSet());
		});

		It("Tells a declaration which the text edit cannot cut apart from no declaration", [this]()
		{
			const FVerseDeclarationSearch Twice = SearchVerseDeclaration(TEXT("Guns := module:\n    a := class{}\nGuns := module:\n    b := class{}\n"), { TEXT("Guns") }, EVerseDeclarationKind::Module);
			TestFalse(TEXT("Two declarations in one file give no block"), Twice.Block.IsSet());
			TestTrue(TEXT("But the file declares the module"), Twice.bIsDeclared);
			const FVerseDeclarationSearch Use = SearchVerseDeclaration(TEXT("using { Guns }\nrock := class{}\n"), { TEXT("Guns") }, EVerseDeclarationKind::Module);
			TestFalse(TEXT("A use of the name declares nothing"), Use.bIsDeclared);
			const FVerseDeclarationSearch EmptyScope = SearchVerseDeclaration(TEXT("Shooter := module{}\nusing { /Pkg/Shooter/Guns }\n"), { TEXT("Shooter"), TEXT("Guns") }, EVerseDeclarationKind::Module);
			TestFalse(TEXT("An empty scope in braces declares nothing in it"), EmptyScope.bIsDeclared);
			const FVerseDeclarationSearch BraceScope = SearchVerseDeclaration(TEXT("Shooter := module{ Guns := module{} }\n"), { TEXT("Shooter"), TEXT("Guns") }, EVerseDeclarationKind::Module);
			TestTrue(TEXT("A scope in braces with the name declares it"), BraceScope.bIsDeclared);
			TestFalse(TEXT("But gives no block to cut"), BraceScope.Block.IsSet());
		});

		It("Finds no declaration inside a body in braces at the indentation of the scope", [this]()
		{
			const FString BlockText = TEXT("Other := module{\nGuns := module{}\n}\nGuns := module:\n    a := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("Guns") }, EVerseDeclarationKind::Module);
			if (TestTrue(TEXT("The module Guns of the file"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The remove keeps the module Guns of the module Other"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("Other := module{\nGuns := module{}\n}\n")));
			}
		});

		It("Finds the brace of a body after a specifier with braces", [this]()
		{
			const FString BlockText = TEXT("rock := class<scoped{/MyGame}>{}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock ends at the brace of its body"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Leaves an empty scope in braces before a block comment after its colon", [this]()
		{
			const FString BlockText = TEXT("Inline := module: <# note #>\n    thing := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("Inline"), TEXT("thing") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class in the module"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The module keeps an empty body in braces, then the comment"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("Inline := module{} <# note #>\n")));
			}
		});

		It("Takes a comment mark in a character literal as code", [this]()
		{
			// The closing brace after '#' ends the body of Other, so Guns sits at the top level of the file
			const FString BlockText = TEXT("Other := module{ Mark:char = '#' }\nGuns := module:\n    a := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("Guns") }, EVerseDeclarationKind::Module);
			if (TestTrue(TEXT("The module Guns after the body of Other"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The remove keeps the module Other"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("Other := module{ Mark:char = '#' }\n")));
			}
		});

		It("Finds a declaration with an attribute on its line", [this]()
		{
			const FString BlockText = TEXT("@editable_marker rock<public> := class{}\n@category(\"Props\") stone := class{}\npebble := class{}\n");
			const TOptional<FVerseDeclarationBlock> Rock = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock after an attribute"), Rock.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock holds its attribute"), RemoveVerseBlock(BlockText, Rock.GetValue()), FString(TEXT("@category(\"Props\") stone := class{}\npebble := class{}\n")));
			}
			TestTrue(TEXT("The class stone after an attribute with an argument"), FindVerseDeclaration(BlockText, { TEXT("stone") }, EVerseDeclarationKind::Definition).IsSet());
			const TOptional<FVerseDeclarationBlock> Pebble = FindVerseDeclaration(BlockText, { TEXT("pebble") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class pebble"), Pebble.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of pebble takes no line of stone as its attribute"), RemoveVerseBlock(BlockText, Pebble.GetValue()),
					FString(TEXT("@editable_marker rock<public> := class{}\n@category(\"Props\") stone := class{}\n")));
			}
		});

		It("Takes the attribute line above a declaration with a bracket in its string", [this]()
		{
			const FString BlockText = TEXT("@doc(\"Hold (left click\")\nrock := class{}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock holds its attribute"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Takes a body in braces which opens on the next line", [this]()
		{
			const FString BlockText = TEXT("EState := module\n{\n    a := class{}\n}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("EState") }, EVerseDeclarationKind::Module);
			if (TestTrue(TEXT("The module EState"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of EState ends at its closing brace"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Finds no declaration of another kind", [this]()
		{
			const FString BlockText = TEXT("rock := module:\n    a := class{}\n");
			TestFalse(TEXT("A module is no class of its name"), SearchVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition).bIsDeclared);
			TestTrue(TEXT("A module is a module of its name"), FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Module).IsSet());
		});

		It("Tells a declaration of a form which the text edit cannot cut apart from no declaration", [this]()
		{
			const FVerseDeclarationSearch NoColon = SearchVerseDeclaration(TEXT("rock := class\n    A:int = 0\n"), { TEXT("rock") }, EVerseDeclarationKind::Definition);
			TestFalse(TEXT("A declaration with no colon and no brace gives no block"), NoColon.Block.IsSet());
			TestTrue(TEXT("But the file declares the class"), NoColon.bIsDeclared);
		});

		It("Ends a body at the end of an indented comment after code", [this]()
		{
			const FString BlockText = TEXT("rock := class:\n    A:int = 0 <#> note\n        more\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock holds the indented comment and keeps stone"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Finds the closing brace in a text with lone CR line breaks", [this]()
		{
			const FString BlockText = TEXT("rock := class{\r    # a note\r}\rstone := class{}\r");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock ends at its closing brace"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\r")));
			}
		});

		It("Takes the attribute above a comment above a declaration", [this]()
		{
			const FString BlockText = TEXT("@editable_marker\n# a note\nrock := class{}\nstone := class{}\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (TestTrue(TEXT("The class rock"), Block.IsSet()))
			{
				TestEqualSensitive(TEXT("The block of rock holds its attribute and the comment"), RemoveVerseBlock(BlockText, Block.GetValue()), FString(TEXT("stone := class{}\n")));
			}
		});

		It("Reads a block comment opened in a line comment past its line", [this]()
		{
			const FString BlockText = TEXT("# a <# b\nrock := class{}\n#>\nstone := class{}\n");
			TestFalse(TEXT("The class rock inside the comment"), FindVerseDeclaration(BlockText, { TEXT("rock") }, EVerseDeclarationKind::Definition).IsSet());
			TestTrue(TEXT("The class stone after the comment"), FindVerseDeclaration(BlockText, { TEXT("stone") }, EVerseDeclarationKind::Definition).IsSet());
		});
	});
	Describe("RenameVersePath", [this]()
	{
		It("Gives the new path of the changed path, and of a path below a changed module only", [this]()
		{
			const FVersePathChange ItemChange{ .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") };
			TestEqualSensitive(TEXT("The changed item, with its domain in another case"), RenameVersePath(TEXT("/mygame/Props/Rock"), ItemChange), FString(TEXT("/MyGame/Props/Stone")));
			TestEqualSensitive(TEXT("No path below an item which is no module"), RenameVersePath(TEXT("/MyGame/Props/Rock/Part"), ItemChange), FString());
			TestEqualSensitive(TEXT("No path with a level in another case"), RenameVersePath(TEXT("/MyGame/props/Rock"), ItemChange), FString());
			const FVersePathChange ModuleChange{ .OldVersePath = TEXT("/MyGame/Props"), .NewVersePath = TEXT("/MyGame/Things"), .bIsModule = true };
			TestEqualSensitive(TEXT("A path below the module"), RenameVersePath(TEXT("/MyGame/Props/Rock"), ModuleChange), FString(TEXT("/MyGame/Things/Rock")));
			TestEqualSensitive(TEXT("The module"), RenameVersePath(TEXT("/MyGame/Props"), ModuleChange), FString(TEXT("/MyGame/Things")));
			TestEqualSensitive(TEXT("No module with a longer name"), RenameVersePath(TEXT("/MyGame/PropsOld/Rock"), ModuleChange), FString());
		});
	});

	Describe("MakeAssetName", [this]()
	{
		It("Takes the Verse suffix out of the name of the asset", [this]()
		{
			FVerseEditItem Variable{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock_asset") };
			Variable.Asset.AssetName = "Rock";
			Variable.Asset.PackageName = "/MyGame/Props/Rock";
			TestEqualSensitive(TEXT("The suffix of the variable"), GetAssetVerseSuffix(Variable), FString(TEXT("_asset")));
			TestEqualSensitive(TEXT("A rename to a name with the suffix"), MakeAssetName(Variable, TEXT("Pebble_asset")), FString(TEXT("Pebble")));
			TestEqualSensitive(TEXT("A name with no suffix"), MakeAssetName(Variable, TEXT("Pebble")), FString(TEXT("Pebble")));

			FVerseEditItem Class{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock") };
			Class.Asset.AssetName = "Rock";
			Class.Asset.PackageName = "/MyGame/Props/Rock";
			TestEqualSensitive(TEXT("The class of the asset has no suffix"), MakeAssetName(Class, TEXT("Pebble_asset")), FString(TEXT("Pebble_asset")));
		});
	});

	Describe("MakeVerseFileFromBlock", [this]()
	{
		It("Takes the using lines of each scope around the block, and the block with no indentation", [this]()
		{
			// The using lines after the block count for the scopes around it, and the one in the body of the class gravel does not
			const FString Text = TEXT("using { /Verse.org/Simulation }\n\nInline := module:\n    using { /MyGame/Props }\n    other := class{}\n    rock<public> := class:\n        A:int = 0\n")
				TEXT("    gravel := class:\n        using { /MyGame/Gravel }\n    using { /MyGame/Later } # A comment\nusing { /Verse.org/Random }\n");
			const TOptional<FVerseDeclarationBlock> Block = FindVerseDeclaration(Text, { TEXT("Inline"), TEXT("rock") }, EVerseDeclarationKind::Definition);
			if (!TestTrue(TEXT("The block of the class rock"), Block.IsSet()))
			{
				return;
			}
			const FString UsingLines = TEXT("using { /Verse.org/Simulation }\nusing { /MyGame/Props }\nusing { /MyGame/Later }\nusing { /Verse.org/Random }\n\n");
			TestEqualSensitive(TEXT("The new file of the copy named stone"), MakeVerseFileFromBlock(Text, *Block, TEXT("stone")),
				UsingLines + TEXT("stone<public> := class:\n    A:int = 0\n"));
			TestEqualSensitive(TEXT("The new file of a copy which keeps the name"), MakeVerseFileFromBlock(Text, *Block, FStringView()),
				UsingLines + TEXT("rock<public> := class:\n    A:int = 0\n"));
		});
	});

	Describe("QualifyRelativeUsings", [this]()
	{
		// The module of a line shows the scope which the line gave, and Kept has no module
		auto FindModule = [](FStringView UsingText, const FString& ScopeVersePath)
		{
			return UsingText.Equals(TEXTVIEW("Kept"), ESearchCase::CaseSensitive) ? FString() : ScopeVersePath / FString(UsingText);
		};

		It("Resolves a relative using line from the inline module around it", [this, FindModule]()
		{
			const FString Text = TEXT("using { Shapes }\nInline := module:\n    using { Tools }\n\n    Inner<public> := module:\n        using { Deep }\n    using { After }\nusing { Last }\n");
			TestEqualSensitive(TEXT("Each line takes the module of its scope, also after a blank line and after the end of an inner module"), QualifyRelativeUsings(Text, TEXT("/MyGame/Props"), FindModule),
				FString(TEXT("using { /MyGame/Props/Shapes }\nInline := module:\n    using { /MyGame/Props/Inline/Tools }\n\n    Inner<public> := module:\n")
					TEXT("        using { /MyGame/Props/Inline/Inner/Deep }\n    using { /MyGame/Props/Inline/After }\nusing { /MyGame/Props/Last }\n")));
		});

		It("Resolves a relative using line of a body in braces from the module of the braces", [this, FindModule]()
		{
			const FString Text = TEXT("Braced := module{\nusing { InBraces }\n}\nNextLine := module\n{\n    using { OnNextLine }\n}\nusing { After }\n");
			TestEqualSensitive(TEXT("Each line takes the module of its braces"), QualifyRelativeUsings(Text, TEXT("/MyGame/Props"), FindModule),
				FString(TEXT("Braced := module{\nusing { /MyGame/Props/Braced/InBraces }\n}\nNextLine := module\n{\n    using { /MyGame/Props/NextLine/OnNextLine }\n}\nusing { /MyGame/Props/After }\n")));
		});

		It("Keeps a using line with a full path or with no module", [this, FindModule]()
		{
			const FString Text = TEXT("using { /MyGame/Full }\nusing { (/MyGame:)Props }\nusing { Kept }\n");
			TestEqualSensitive(TEXT("The lines stay"), QualifyRelativeUsings(Text, TEXT("/MyGame/Props"), FindModule), Text);
		});
	});

	Describe("MakeMovedDefinitionChanges", [this]()
	{
		It("Changes the Verse path of each definition of a moved file", [this]()
		{
			const FString Root = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*Root, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			const FString OldFolder = Root / TEXT("Props");
			const FString NewFolder = Root / TEXT("Moved/Props");
			TestTrue(TEXT("The file which moves"), FFileHelper::SaveStringToFile(TEXT("rock := class{}\nInline<public> := module:\n    pebble := class{}\nMake(X:int):int = X\nvar<private> Score:int = 0\n"),
				*(OldFolder / TEXT("rocks.verse"))));
			TestTrue(TEXT("The file which stays"), FFileHelper::SaveStringToFile(TEXT("boulder := class{}\n"), *(OldFolder / TEXT("boulders.verse"))));
			const TArray<FVerseCodeActions::FFolderDefinition> Definitions = FVerseCodeActions::FindFolderDefinitions(OldFolder);
			TestTrue(TEXT("The file moves"), IFileManager::Get().Move(*(NewFolder / TEXT("rocks.verse")), *(OldFolder / TEXT("rocks.verse"))));
			const TArray<FVersePathChange> Changes = FVerseCodeActions::MakeMovedDefinitionChanges(Definitions, OldFolder, TEXT("/MyGame/Props"), NewFolder, TEXT("/MyGame/Moved/Props"));
			if (!TestEqual(TEXT("One change for each definition of the moved file"), Changes.Num(), 4))
			{
				return;
			}
			const TCHAR* Names[] = { TEXT("rock"), TEXT("Inline"), TEXT("Make"), TEXT("Score") };
			for (int32 Index = 0; Index < Changes.Num(); ++Index)
			{
				TestEqualSensitive(TEXT("The old path"), Changes[Index].OldVersePath, FString(TEXT("/MyGame/Props/")) + Names[Index]);
				TestEqualSensitive(TEXT("The new path"), Changes[Index].NewVersePath, FString(TEXT("/MyGame/Moved/Props/")) + Names[Index]);
				TestEqual(TEXT("Only the inline module is a module"), Changes[Index].bIsModule, Index == 1);
			}
		});

		It("Changes the module of a subfolder which moved whole, with no change below it", [this]()
		{
			const FString Root = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*Root, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			const FString OldFolder = Root / TEXT("Props");
			const FString NewFolder = Root / TEXT("Moved/Props");
			TestTrue(TEXT("The file of the subfolder Whole"), FFileHelper::SaveStringToFile(TEXT("stone := class{}\n"), *(OldFolder / TEXT("Whole/stones.verse"))));
			TestTrue(TEXT("The file of the subfolder Part which moves"), FFileHelper::SaveStringToFile(TEXT("gravel := class{}\n"), *(OldFolder / TEXT("Part/gravels.verse"))));
			TestTrue(TEXT("The file of the subfolder Part which stays"), FFileHelper::SaveStringToFile(TEXT("sand := class{}\n"), *(OldFolder / TEXT("Part/sands.verse"))));
			const TArray<FVerseCodeActions::FFolderDefinition> Definitions = FVerseCodeActions::FindFolderDefinitions(OldFolder);
			TestTrue(TEXT("The subfolder Whole moves"), IFileManager::Get().Move(*(NewFolder / TEXT("Whole/stones.verse")), *(OldFolder / TEXT("Whole/stones.verse"))));
			TestTrue(TEXT("A file of the subfolder Part moves"), IFileManager::Get().Move(*(NewFolder / TEXT("Part/gravels.verse")), *(OldFolder / TEXT("Part/gravels.verse"))));
			const TArray<FVersePathChange> Changes = FVerseCodeActions::MakeMovedDefinitionChanges(Definitions, OldFolder, TEXT("/MyGame/Props"), NewFolder, TEXT("/MyGame/Moved/Props"));
			if (!TestEqual(TEXT("The module of Whole and the class of Part which moved"), Changes.Num(), 2))
			{
				return;
			}
			TestEqualSensitive(TEXT("The module of the subfolder Whole"), Changes[0].OldVersePath, FString(TEXT("/MyGame/Props/Whole")));
			TestTrue(TEXT("The subfolder Whole is a module"), Changes[0].bIsModule);
			TestEqualSensitive(TEXT("The class of the subfolder Part which moved"), Changes[1].NewVersePath, FString(TEXT("/MyGame/Moved/Props/Part/gravel")));
		});
	});

	Describe("RewriteVerseFullNamesInPackages", [this]()
	{
		It("Rewrites the files of each editable package from the module of their folder", [this]()
		{
			const FString Root = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*Root, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			const FString Text = TEXT("D := Props.Rock{}\n");
			const FString GameFile = Root / TEXT("MyGame/Uses/A.verse");
			const FString OtherFile = Root / TEXT("Other/Place/B.verse");
			const FString ReadOnlyFile = Root / TEXT("MyGame/Locked/Uses/C.verse");
			for (const FString& File : { GameFile, OtherFile, ReadOnlyFile })
			{
				TestTrue(TEXT("The test file is written"), FFileHelper::SaveStringToFile(Text, *File));
			}
			const FVerseEditSources Sources{
				.Packages = {
					FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = Root / TEXT("MyGame"), .Name = TEXT("MyGame") },
					FVersePackagePath{ .VersePath = TEXT("/Other"), .bIsReadOnly = false, .DirPath = Root / TEXT("Other"), .Name = TEXT("Other") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Locked"), .bIsReadOnly = true, .DirPath = Root / TEXT("MyGame/Locked"), .Name = TEXT("Locked") },
				},
			};
			FVerseCodeActions::RewriteVerseFullNamesInPackages(Sources, { FVersePathChange{ .OldVersePath = TEXT("/MyGame/Props/Rock"), .NewVersePath = TEXT("/MyGame/Props/Stone") } });

			auto ReadFile = [](const FString& File)
			{
				FString FileText;
				FFileHelper::LoadFileToString(FileText, *File);
				return FileText;
			};
			TestEqualSensitive(TEXT("A file in the module /MyGame/Uses reaches Props of /MyGame"), ReadFile(GameFile), FString(TEXT("D := Props.Stone{}\n")));
			TestEqualSensitive(TEXT("A file in the module /Other/Place does not"), ReadFile(OtherFile), Text);
			TestEqualSensitive(TEXT("A read-only package inside the folder of an editable package keeps its files"), ReadFile(ReadOnlyFile), Text);
		});
	});

	Describe("FindSharedEditError", [this]()
	{
		const FVerseEditSources Sources{
			.Packages = {
				FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Plugins/MyGame/Content"), .Name = TEXT("MyGame") },
				FVersePackagePath{ .VersePath = TEXT("/Fortnite.com"), .bIsReadOnly = true, .DirPath = TEXT("/Engine/Fortnite"), .Name = TEXT("Fortnite") },
			},
			.Plugins = {
				FVersePackagePath{ .VersePath = TEXT("/MyGame/Mixed/Extra"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Plugins/Extra/Content"), .Name = TEXT("Extra") },
			},
		};
		auto IsRefused = [Sources](EVerseEditItemKind Kind, const TCHAR* Name, const TCHAR* VersePath, EVerseEditKind EditKind)
		{
			return FindSharedEditError(FVerseEditItem{ .Kind = Kind, .Name = Name, .VersePath = VersePath }, EditKind, Sources).IsSet();
		};

		It("LetsTheKindOfTheEditDecideForAnItemOfAnEditablePackage", [this, IsRefused]()
		{
			TestFalse(TEXT("An asset"), IsRefused(EVerseEditItemKind::Asset, TEXT("Rock"), TEXT("/MyGame/Props/Rock"), EVerseEditKind::Delete));
			TestFalse(TEXT("A folder module"), IsRefused(EVerseEditItemKind::FolderModule, TEXT("Props"), TEXT("/MyGame/Props"), EVerseEditKind::Delete));
			TestFalse(TEXT("An item of the domain in another case"), IsRefused(EVerseEditItemKind::Asset, TEXT("Rock"), TEXT("/mygame/Props/Rock"), EVerseEditKind::Delete));
		});

		It("RefusesAReadOnlyItem", [this, IsRefused]()
		{
			TestTrue(TEXT("An item of a read-only package"), IsRefused(EVerseEditItemKind::VerseDefinition, TEXT("device"), TEXT("/Fortnite.com/Devices/device"), EVerseEditKind::Delete));
			TestTrue(TEXT("An item of no package"), IsRefused(EVerseEditItemKind::Asset, TEXT("Thing"), TEXT("/Nowhere/Thing"), EVerseEditKind::Delete));
		});

		It("RefusesTheRootOfAPluginAndADomain", [this, IsRefused]()
		{
			TestTrue(TEXT("The root of a plugin"), IsRefused(EVerseEditItemKind::FolderModule, TEXT("MyGame"), TEXT("/MyGame"), EVerseEditKind::Delete));
			TestTrue(TEXT("A domain of a read-only package"), IsRefused(EVerseEditItemKind::Domain, TEXT("Fortnite.com"), TEXT("/Fortnite.com"), EVerseEditKind::Delete));
			TestTrue(TEXT("A domain of no package"), IsRefused(EVerseEditItemKind::Domain, TEXT("Shared"), TEXT("/Shared"), EVerseEditKind::Delete));
		});

		It("Refuses a module which holds the root of a plugin", [this, IsRefused]()
		{
			TestTrue(TEXT("The delete of the module"), IsRefused(EVerseEditItemKind::FolderModule, TEXT("Mixed"), TEXT("/MyGame/Mixed"), EVerseEditKind::Delete));
		});

		It("Refuses the plugin root which shares its module with a folder of another plugin", [this]()
		{
			const FString GameFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*GameFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Shooter of MyGame exists"), IFileManager::Get().MakeDirectory(*(GameFolder / TEXT("Shooter")), /*Tree=*/ true));
			const FVerseEditSources Sources{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = GameFolder, .Name = TEXT("MyGame") } },
				.Plugins = { FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Plugins/ShooterKit/Content"), .Name = TEXT("ShooterKit") } },
			};
			const TOptional<FText> Error = FindSharedEditError(FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Shooter"), .VersePath = TEXT("/MyGame/Shooter") },
				EVerseEditKind::Delete, Sources);
			TestTrue(TEXT("The delete of the root is refused"), Error.IsSet());
			const TOptional<FText> InnerError = FindSharedEditError(FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Shooter/Guns") },
				EVerseEditKind::Delete, Sources);
			TestFalse(TEXT("A module below the root, with a folder in each plugin, can change"), InnerError.IsSet());
		});

		It("Marks a plugin of Epic in a read-only domain as read-only", [this]()
		{
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/Fortnite.com"), .bIsReadOnly = true, .Name = TEXT("Fortnite") },
				FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .Name = TEXT("MyGame") },
			};
			TestTrue(TEXT("A plugin with no Verse scope at /Fortnite.com/Season"),
				IsReadOnlyVersePlugin(FVersePackagePath{ .VersePath = TEXT("/Fortnite.com/Season"), .bIsReadOnly = false, .Name = TEXT("Season") }, Packages));
			TestFalse(TEXT("A plugin of the project at /MyGame/Kit"),
				IsReadOnlyVersePlugin(FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = false, .Name = TEXT("Kit") }, Packages));
		});

		It("Marks a plugin with a read-only package as read-only", [this]()
		{
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Content"), .Name = TEXT("MyGame") },
				FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = true, .DirPath = TEXT("/Project/Plugins/Kit/Content"), .Name = TEXT("Kit") },
			};
			TestTrue(TEXT("The plugin of a package with only a digest"), IsReadOnlyVersePlugin(
				FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Plugins/Kit/Content"), .Name = TEXT("Kit") }, Packages));
		});

		It("Lets an editable package above a read-only one take its items", [this]()
		{
			const FVerseEditSources Sources{
				.Packages = {
					FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Content"), .Name = TEXT("MyGame") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter"), .bIsReadOnly = true, .DirPath = TEXT("/Engine/Shooter"), .Name = TEXT("Shooter") },
				},
			};
			TestFalse(TEXT("A module, whose folder of /MyGame FindItemsToEdit edits"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Shooter/Guns") }, EVerseEditKind::Delete, Sources).IsSet());
			TestFalse(TEXT("A class at the Verse path of the read-only package, which the file of /MyGame can declare"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("gun"), .VersePath = TEXT("/MyGame/Shooter/gun") }, EVerseEditKind::Delete, Sources).IsSet());
		});

		It("Refuses an inline module which holds the root of a plugin", [this]()
		{
			const FVerseEditSources Sources{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Content"), .Name = TEXT("MyGame") } },
				.Plugins = { FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter/Weapons"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Plugins/ShooterKit/Content"), .Name = TEXT("ShooterKit") } },
			};
			TestTrue(TEXT("The delete of the inline module Shooter"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Shooter"), .VersePath = TEXT("/MyGame/Shooter") }, EVerseEditKind::Delete, Sources).IsSet());
			TestFalse(TEXT("An inline module beside it"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Props"), .VersePath = TEXT("/MyGame/Props") }, EVerseEditKind::Delete, Sources).IsSet());
		});

		It("Takes the package or the plugin which holds the file of an asset", [this]()
		{
			// The plugins share the Verse path /MyGame/Props, and the file of each asset is in the folder of one of them
			const FVerseEditSources Sources{
				.Plugins = {
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Props"), .bIsReadOnly = false, .DirPath = FPaths::ProjectContentDir(), .Name = TEXT("Editable") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Props"), .bIsReadOnly = true, .DirPath = FPaths::EngineContentDir(), .Name = TEXT("ReadOnly") },
				},
			};
			const FTopLevelAssetPath StaticMesh(TEXT("/Script/Engine"), TEXT("StaticMesh"));
			const FAssetData EditableRock(TEXT("/Game/VerseEditTest/Rock"), TEXT("/Game/VerseEditTest"), TEXT("Rock"), StaticMesh);
			const FAssetData ReadOnlyRock(TEXT("/Engine/VerseEditTest/Rock"), TEXT("/Engine/VerseEditTest"), TEXT("Rock"), StaticMesh);
			TestFalse(TEXT("An asset in the folder of the editable plugin"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock"), .VersePath = TEXT("/MyGame/Props/Rock"), .Asset = EditableRock }, EVerseEditKind::Delete, Sources).IsSet());
			TestTrue(TEXT("An asset in the folder of the read-only plugin"), FindSharedEditError(
				FVerseEditItem{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock"), .VersePath = TEXT("/MyGame/Props/Rock"), .Asset = ReadOnlyRock }, EVerseEditKind::Delete, Sources).IsSet());
		});
	});

	Describe("FindItemsToEdit", [this]()
	{
		It("Drops each item which another selected item covers", [this]()
		{
			const FAssetData Rock(TEXT("/MyGame/Props/Rock"), TEXT("/MyGame/Props"), TEXT("Rock"), FTopLevelAssetPath(TEXT("/Script/Engine"), TEXT("StaticMesh")));
			TArray<FVerseEditItem> Items = {
				FVerseEditItem{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock"), .VersePath = TEXT("/MyGame/Props/Rock"), .Asset = Rock },
				FVerseEditItem{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock_asset"), .VersePath = TEXT("/MyGame/Props/Rock_asset"), .Asset = Rock },
				FVerseEditItem{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Inline"), .VersePath = TEXT("/MyGame/Inline") },
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("thing"), .VersePath = TEXT("/MyGame/Inline/thing") },
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(MoveTemp(Items), EVerseEditKind::Delete, FVerseEditSources(), Reason);
			if (TestTrue(TEXT("The items to edit"), EditedItems.IsSet()))
			{
				TArray<FString> VersePaths;
				for (const FVerseEditItem& Item : *EditedItems)
				{
					VersePaths.Add(Item.VersePath);
				}
				TestEqual(TEXT("The class of the asset and the module"), VersePaths, TArray<FString>{ TEXT("/MyGame/Props/Rock"), TEXT("/MyGame/Inline") });
			}
		});

		It("Gives a module one item for each editable folder", [this]()
		{
			const FString TestFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*TestFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			const FString GameFolder = TestFolder / TEXT("MyGame");
			const FString KitFolder = TestFolder / TEXT("ShooterKit");
			const FString EpicFolder = TestFolder / TEXT("Epic");
			for (const FString& Folder : { GameFolder / TEXT("Shooter/Guns"), KitFolder / TEXT("Guns"), EpicFolder / TEXT("Guns") })
			{
				TestTrue(*FString::Printf(TEXT("The folder %s exists"), *Folder), IFileManager::Get().MakeDirectory(*Folder, /*Tree=*/ true));
			}
			const FVerseEditSources Sources{
				.Packages = {
					FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = GameFolder, .Name = TEXT("MyGame") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter"), .bIsReadOnly = false, .DirPath = KitFolder, .Name = TEXT("ShooterKit") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter"), .bIsReadOnly = true, .DirPath = EpicFolder, .Name = TEXT("Epic") },
				},
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(
				{ FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Shooter/Guns") } }, EVerseEditKind::Delete, Sources, Reason);
			if (TestTrue(TEXT("The items to edit"), EditedItems.IsSet()))
			{
				TArray<FString> Folders;
				for (const FVerseEditItem& Item : *EditedItems)
				{
					Folders.Add(FPaths::ConvertRelativePathToFull(Item.Folder));
				}
				Folders.Sort();
				TArray<FString> ExpectedFolders = { FPaths::ConvertRelativePathToFull(GameFolder / TEXT("Shooter/Guns")), FPaths::ConvertRelativePathToFull(KitFolder / TEXT("Guns")) };
				ExpectedFolders.Sort();
				TestEqual(TEXT("The folder of MyGame and of ShooterKit, and not of the read-only package"), Folders, ExpectedFolders);
			}

			const TOptional<TArray<FVerseEditItem>> ReadOnlyItems = FindItemsToEdit(
				{ FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Shooter/Guns") } }, EVerseEditKind::Delete,
				FVerseEditSources{ .Packages = { Sources.Packages[2] } }, Reason);
			TestFalse(TEXT("A module with read-only folders only is refused"), ReadOnlyItems.IsSet());
			TestFalse(TEXT("With a reason"), Reason.IsEmpty());
		});

		It("Keeps an asset of an inline module, as its file is in a folder", [this]()
		{
			const FAssetData Rock(TEXT("/MyGame/Props/Rock"), TEXT("/MyGame/Props"), TEXT("Rock"), FTopLevelAssetPath(TEXT("/Script/Engine"), TEXT("StaticMesh")));
			TArray<FVerseEditItem> Items = {
				FVerseEditItem{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Inline"), .VersePath = TEXT("/MyGame/Inline") },
				FVerseEditItem{ .Kind = EVerseEditItemKind::Asset, .Name = TEXT("Rock_asset"), .VersePath = TEXT("/MyGame/Inline/Rock_asset"), .Asset = Rock },
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(MoveTemp(Items), EVerseEditKind::Delete, FVerseEditSources(), Reason);
			if (TestTrue(TEXT("The items to edit"), EditedItems.IsSet()))
			{
				TestEqual(TEXT("The module and the asset of its field"), EditedItems->Num(), 2);
			}
		});

		It("Keeps an item below the Verse path of a class", [this]()
		{
			TArray<FVerseEditItem> Items = {
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("rock"), .VersePath = TEXT("/MyGame/Props/rock") },
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("pebble"), .VersePath = TEXT("/MyGame/Props/rock/pebble") },
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(MoveTemp(Items), EVerseEditKind::Delete, FVerseEditSources(), Reason);
			if (TestTrue(TEXT("The items to edit"), EditedItems.IsSet()))
			{
				TestEqual(TEXT("Both items, as only a module holds other items"), EditedItems->Num(), 2);
			}
		});

		It("Takes no folder of a read-only package inside the folder of an editable plugin", [this]()
		{
			const FString PluginFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PluginFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(PluginFolder / TEXT("Epic/Guns")), /*Tree=*/ true));
			const FVerseEditSources Sources{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/Fortnite.com/Epic"), .bIsReadOnly = true, .DirPath = PluginFolder / TEXT("Epic"), .Name = TEXT("Epic") } },
				.Plugins = { FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = false, .DirPath = PluginFolder, .Name = TEXT("Kit") } },
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(
				{ FVerseEditItem{ .Kind = EVerseEditItemKind::VirtualModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Kit/Epic/Guns") } }, EVerseEditKind::Delete, Sources, Reason);
			TestFalse(TEXT("The virtual module in the folder of the read-only package is refused"), EditedItems.IsSet());
			TestFalse(TEXT("With a reason"), Reason.IsEmpty());
		});

		It("Takes no folder which a read-only package shares with an editable one", [this]()
		{
			const FString GameFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*GameFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(GameFolder / TEXT("Shooter/Guns")), /*Tree=*/ true));
			const FVerseEditSources Sources{
				.Packages = {
					FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = GameFolder, .Name = TEXT("MyGame") },
					FVersePackagePath{ .VersePath = TEXT("/MyGame/Shooter"), .bIsReadOnly = true, .DirPath = GameFolder / TEXT("Shooter"), .Name = TEXT("Epic") },
				},
			};
			FText Reason;
			const TOptional<TArray<FVerseEditItem>> EditedItems = FindItemsToEdit(
				{ FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/MyGame/Shooter/Guns") } }, EVerseEditKind::Delete, Sources, Reason);
			TestFalse(TEXT("The folder of the read-only package is refused"), EditedItems.IsSet());
			TestFalse(TEXT("With a reason"), Reason.IsEmpty());
		});
	});

	Describe("MakeRename", [this]()
	{
		It("Renames a class after a failed build, with its file only when the file holds the class alone", [this]()
		{
			// The rename marks the new file for add. Source control refuses a file of the Intermediate folder, or keeps its pending add after
			// the cleanup deletes the file
			if (ISourceControlModule::Get().IsEnabled())
			{
				AddInfo(TEXT("Skipped: the rename marks its new file for add, so the test runs with source control off."));
				return;
			}
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Props exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Props")), /*Tree=*/ true));
			const FString RockFile = PackageFolder / TEXT("Props/rock.verse");
			// The file of the class stone has its name, and the class pebble keeps it from a move
			const FString StoneFile = PackageFolder / TEXT("Props/stone.verse");
			TestTrue(TEXT("The file of the class rock"), FFileHelper::SaveStringToFile(TEXT("rock := class:\n    A:int = 0\n"), *RockFile));
			TestTrue(TEXT("The file of two classes"), FFileHelper::SaveStringToFile(TEXT("stone := class{}\n\npebble := class{}\n"), *StoneFile));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseRenameTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseRenameTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};
			auto ReadFile = [](const FString& FilePath)
			{
				FString Text;
				FFileHelper::LoadFileToString(Text, *FilePath);
				return Text;
			};

			FText Reason;
			const TFunction<FString()> RockRename = FVerseCodeActions(FailedBuild).MakeRename(
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("rock"), .VersePath = TEXT("/VerseRenameTest/Props/rock") }, TEXT("boulder"), Reason);
			if (!TestTrue(TEXT("A text rename of the class rock"), static_cast<bool>(RockRename)))
			{
				return;
			}
			TestEqualSensitive(TEXT("The new Verse path of the class"), RockRename(), FString(TEXT("/VerseRenameTest/Props/boulder")));
			TestFalse(TEXT("The old file is gone"), IFileManager::Get().FileExists(*RockFile));
			TestEqualSensitive(TEXT("The file of the new name holds the renamed class"), ReadFile(PackageFolder / TEXT("Props/boulder.verse")), FString(TEXT("boulder := class:\n    A:int = 0\n")));

			const TFunction<FString()> StoneRename = FVerseCodeActions(FailedBuild).MakeRename(
				FVerseEditItem{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("stone"), .VersePath = TEXT("/VerseRenameTest/Props/stone") }, TEXT("slab"), Reason);
			if (!TestTrue(TEXT("A text rename of the class stone"), static_cast<bool>(StoneRename)))
			{
				return;
			}
			TestEqualSensitive(TEXT("The new Verse path of the other class"), StoneRename(), FString(TEXT("/VerseRenameTest/Props/slab")));
			TestEqualSensitive(TEXT("The file of two classes keeps its name"), ReadFile(StoneFile), FString(TEXT("slab := class{}\n\npebble := class{}\n")));
			TestFalse(TEXT("No file of the new name"), IFileManager::Get().FileExists(*(PackageFolder / TEXT("Props/slab.verse"))));
		});
	});

	Describe("MakeTransfer", [this]()
	{
		It("Duplicates, copies and moves a class, with its whole file only when the file holds the class alone", [this]()
		{
			// A copy and a move mark their new file for add. Source control refuses a file of the Intermediate folder, or keeps its pending add
			// after the cleanup deletes the file
			if (ISourceControlModule::Get().IsEnabled())
			{
				AddInfo(TEXT("Skipped: a copy marks its new file for add, so the test runs with source control off."));
				return;
			}
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Props exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Props")), /*Tree=*/ true));
			TestTrue(TEXT("The folder Rocks exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Rocks")), /*Tree=*/ true));
			const FString RockFile = PackageFolder / TEXT("Props/rock.verse");
			const FString StoneFile = PackageFolder / TEXT("Props/stone.verse");
			TestTrue(TEXT("The file of the class rock"), FFileHelper::SaveStringToFile(TEXT("# A rock\nrock := class:\n    A:int = 0\n"), *RockFile));
			TestTrue(TEXT("The file of a class and an inline module"), FFileHelper::SaveStringToFile(TEXT("stone := class{}\n\nInline := module:\n    pebble := class{}\n"), *StoneFile));
			// The file boulder.verse declares no boulder, so only the file takes the name
			TestTrue(TEXT("The file of another name"), FFileHelper::SaveStringToFile(TEXT("other := class{}\n"), *(PackageFolder / TEXT("Props/boulder.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseTransferTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseTransferTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};
			auto ReadFile = [](const FString& FilePath)
			{
				FString Text;
				FFileHelper::LoadFileToString(Text, *FilePath);
				return Text;
			};
			const FVerseEditTarget Props{ .VersePath = TEXT("/VerseTransferTest/Props") };
			const FVerseEditTarget Rocks{ .VersePath = TEXT("/VerseTransferTest/Rocks"), .Folder = PackageFolder / TEXT("Rocks"), .RootVersePath = TEXT("/VerseTransferTest"),
				.RootName = TEXT("VerseTransferTest") };
			const FVerseEditItem Rock{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("rock"), .VersePath = TEXT("/VerseTransferTest/Props/rock") };

			FText Reason;
			const TFunction<FString()> RockDuplicate = FVerseCodeActions(FailedBuild).MakeTransfer(Rock, Props, TEXT("rock1"), EVerseEditKind::Duplicate, Reason);
			if (!TestTrue(TEXT("A duplicate of the class rock"), static_cast<bool>(RockDuplicate)))
			{
				return;
			}
			TestEqualSensitive(TEXT("The Verse path of the copy"), RockDuplicate(), FString(TEXT("/VerseTransferTest/Props/rock1")));
			TestEqualSensitive(TEXT("The copy takes the whole file"), ReadFile(PackageFolder / TEXT("Props/rock1.verse")), FString(TEXT("# A rock\nrock1 := class:\n    A:int = 0\n")));
			TestEqualSensitive(TEXT("The file of the class stays as it was"), ReadFile(RockFile), FString(TEXT("# A rock\nrock := class:\n    A:int = 0\n")));
			TestFalse(TEXT("No duplicate into a file which exists"), static_cast<bool>(FVerseCodeActions(FailedBuild).MakeTransfer(Rock, Props, TEXT("boulder"), EVerseEditKind::Duplicate, Reason)));

			const FVerseEditItem Pebble{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("pebble"), .VersePath = TEXT("/VerseTransferTest/Props/Inline/pebble") };
			const TFunction<FString()> PebbleCopy = FVerseCodeActions(FailedBuild).MakeTransfer(Pebble, { .VersePath = TEXT("/VerseTransferTest/Props/Inline") }, TEXT("pebble1"),
				EVerseEditKind::Copy, Reason);
			if (!TestTrue(TEXT("A copy of the class pebble into its inline module"), static_cast<bool>(PebbleCopy)))
			{
				return;
			}
			TestEqualSensitive(TEXT("The Verse path of the copy in the inline module"), PebbleCopy(), FString(TEXT("/VerseTransferTest/Props/Inline/pebble1")));
			TestEqualSensitive(TEXT("The copy goes after the class, in its file"), ReadFile(StoneFile),
				FString(TEXT("stone := class{}\n\nInline := module:\n    pebble := class{}\n    pebble1 := class{}\n")));

			const FVerseEditItem Stone{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("stone"), .VersePath = TEXT("/VerseTransferTest/Props/stone") };
			const TFunction<FString()> StoneMove = FVerseCodeActions(FailedBuild).MakeTransfer(Stone, Rocks, TEXT("stone"), EVerseEditKind::Move, Reason);
			if (!TestTrue(TEXT("A move of the class stone"), static_cast<bool>(StoneMove)))
			{
				return;
			}
			TestEqualSensitive(TEXT("The Verse path after the move"), StoneMove(), FString(TEXT("/VerseTransferTest/Rocks/stone")));
			TestEqualSensitive(TEXT("The new file holds the class alone"), ReadFile(PackageFolder / TEXT("Rocks/stone.verse")), FString(TEXT("stone := class{}\n")));
			TestEqualSensitive(TEXT("The old file keeps the other definitions"), ReadFile(StoneFile),
				FString(TEXT("Inline := module:\n    pebble := class{}\n    pebble1 := class{}\n")));
		});
	});

	Describe("MakeDelete", [this]()
	{
		It("Picks the delete of a class by the state of the Verse Code Model", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Props exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Props")), /*Tree=*/ true));
			TestTrue(TEXT("The file of the classes"), FFileHelper::SaveStringToFile(TEXT("rock := class:\n    A:int = 0\n\nstone := class:\n    B:int = 0\n"), *(PackageFolder / TEXT("Props/props.verse"))));
			const FVersePackagePath Package{ .VersePath = TEXT("/VerseDeleteTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseDeleteTest") };
			const FVerseEditItem Rock{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("rock"), .VersePath = TEXT("/VerseDeleteTest/Props/rock") };

			FText Reason;
			const FVerseEditSources FailedBuild{ .Packages = { Package }, .CodeModelState = EVerseCodeModelState::LastBuildFailed };
			TestTrue(TEXT("A text delete after a failed build"), static_cast<bool>(FVerseCodeActions(FailedBuild).MakeDelete(Rock, Reason)));

			const FVerseEditSources Building{ .Packages = { Package }, .CodeModelState = EVerseCodeModelState::Building };
			TestFalse(TEXT("No delete while a build runs"), static_cast<bool>(FVerseCodeActions(Building).MakeDelete(Rock, Reason)));
			TestFalse(TEXT("With a reason"), Reason.IsEmpty());

			FVersePackagePath ReadOnlyPackage = Package;
			ReadOnlyPackage.bIsReadOnly = true;
			const FVerseEditItem Stone{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("stone"), .VersePath = TEXT("/VerseDeleteTest/Props/stone") };
			const FVerseEditSources ReadOnlyFailedBuild{ .Packages = { ReadOnlyPackage }, .CodeModelState = EVerseCodeModelState::LastBuildFailed };
			TestFalse(TEXT("No text delete in the file of a read-only package"), static_cast<bool>(FVerseCodeActions(ReadOnlyFailedBuild).MakeDelete(Stone, Reason)));
		});

		It("Deletes the declarations of a module in the files above its folder", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			for (const TCHAR* Folder : { TEXT("Shooter/Guns"), TEXT("Shooter/Ammo"), TEXT("Props") })
			{
				TestTrue(*FString::Printf(TEXT("The folder %s exists"), Folder), IFileManager::Get().MakeDirectory(*(PackageFolder / Folder), /*Tree=*/ true));
			}
			// Guns has a folder and a declaration in the folder Shooter. Ammo has a folder and a declaration inside the inline module Shooter of a
			// file of the package folder
			TestTrue(TEXT("The file of the folder Shooter"), FFileHelper::SaveStringToFile(TEXT("Guns := module:\n    pistol := class:\n        A:int = 0\n\nother := class{}\n"), *(PackageFolder / TEXT("Shooter/shooter.verse"))));
			TestTrue(TEXT("The file of the package folder"), FFileHelper::SaveStringToFile(TEXT("Shooter := module:\n    Ammo := module:\n        shell := class{}\n"), *(PackageFolder / TEXT("root.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseDeleteTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseDeleteTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};
			auto MakeFolderModule = [](const TCHAR* Name, const TCHAR* VersePath)
			{
				return FVerseEditItem{ .Kind = EVerseEditItemKind::FolderModule, .Name = Name, .VersePath = VersePath };
			};

			auto ReadFile = [](const FString& FilePath)
			{
				FString Text;
				FFileHelper::LoadFileToString(Text, *FilePath);
				return Text;
			};

			FText Reason;
			const TFunction<FString()> GunsDelete = FVerseCodeActions(FailedBuild).MakeModuleDeclarationsDelete(MakeFolderModule(TEXT("Guns"), TEXT("/VerseDeleteTest/Shooter/Guns")), Reason);
			if (TestTrue(TEXT("A delete of the declaration in the folder above"), static_cast<bool>(GunsDelete)))
			{
				TestEqualSensitive(TEXT("The delete returns the Verse path of the module"), GunsDelete(), FString(TEXT("/VerseDeleteTest/Shooter/Guns")));
				TestEqualSensitive(TEXT("The file keeps its other class"), ReadFile(PackageFolder / TEXT("Shooter/shooter.verse")), FString(TEXT("other := class{}\n")));
			}
			const TFunction<FString()> AmmoDelete = FVerseCodeActions(FailedBuild).MakeModuleDeclarationsDelete(MakeFolderModule(TEXT("Ammo"), TEXT("/VerseDeleteTest/Shooter/Ammo")), Reason);
			if (TestTrue(TEXT("A delete of the declaration inside an inline module of a folder further up"), static_cast<bool>(AmmoDelete)))
			{
				TestEqualSensitive(TEXT("The delete returns the Verse path of the module"), AmmoDelete(), FString(TEXT("/VerseDeleteTest/Shooter/Ammo")));
				TestEqualSensitive(TEXT("The inline module around it keeps an empty body"), ReadFile(PackageFolder / TEXT("root.verse")), FString(TEXT("Shooter := module{}\n")));
			}
			TestFalse(TEXT("No delete for a folder module with no declaration"),
				static_cast<bool>(FVerseCodeActions(FailedBuild).MakeModuleDeclarationsDelete(MakeFolderModule(TEXT("Props"), TEXT("/VerseDeleteTest/Props")), Reason)));
			TestTrue(TEXT("And no reason, so the folder delete runs alone"), Reason.IsEmpty());
		});

		It("Refuses the delete of a module with a declaration which the text edit cannot cut", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Guns")), /*Tree=*/ true));
			TestTrue(TEXT("The file with two declarations"), FFileHelper::SaveStringToFile(TEXT("Guns := module:\n    a := class{}\nGuns := module:\n    b := class{}\n"), *(PackageFolder / TEXT("root.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseDeleteTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseDeleteTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};
			FText Reason;
			const FVerseEditItem Guns{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/VerseDeleteTest/Guns") };
			TestFalse(TEXT("No delete of the declarations"), static_cast<bool>(FVerseCodeActions(FailedBuild).MakeModuleDeclarationsDelete(Guns, Reason)));
			TestFalse(TEXT("With a reason, so the folder delete does not run alone"), Reason.IsEmpty());
		});

		It("Refuses the delete of a module declaration while a build runs", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Guns")), /*Tree=*/ true));
			TestTrue(TEXT("The file of the package folder"), FFileHelper::SaveStringToFile(TEXT("Guns := module:\n    pistol := class{}\n"), *(PackageFolder / TEXT("root.verse"))));
			// FindDeclarationSources keeps its answers for the frame by Verse path, so this test takes a Verse path of its own
			const FVerseEditSources Building{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseBuildTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseBuildTest") } },
				.CodeModelState = EVerseCodeModelState::Building,
			};

			FText Reason;
			const FVerseEditItem Guns{ .Kind = EVerseEditItemKind::FolderModule, .Name = TEXT("Guns"), .VersePath = TEXT("/VerseBuildTest/Guns") };
			TestFalse(TEXT("No delete of the declaration"), static_cast<bool>(FVerseCodeActions(Building).MakeModuleDeclarationsDelete(Guns, Reason)));
			const FText BuildReason = FText::Format(NSLOCTEXT("VerseCodeActions", "ModuleDeclarationsBuildRuns", "Cannot delete ``{0}`` while the Verse build runs."), FText::FromString(TEXT("Guns")));
			TestEqualSensitive(TEXT("With the reason of the build"), Reason.ToString(), BuildReason.ToString());
		});

		It("Deletes an inline module declared in two files", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The package folder exists"), IFileManager::Get().MakeDirectory(*PackageFolder, /*Tree=*/ true));
			TestTrue(TEXT("The first file"), FFileHelper::SaveStringToFile(TEXT("Inline := module:\n    rock := class{}\n\nstone := class{}\n"), *(PackageFolder / TEXT("a.verse"))));
			TestTrue(TEXT("The second file"), FFileHelper::SaveStringToFile(TEXT("Inline := module:\n    pebble := class{}\n\ngravel := class{}\n"), *(PackageFolder / TEXT("b.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseDeleteTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseDeleteTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};

			FText Reason;
			const FVerseEditItem Inline{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Inline"), .VersePath = TEXT("/VerseDeleteTest/Inline") };
			const TFunction<FString()> Delete = FVerseCodeActions(FailedBuild).MakeDelete(Inline, Reason);
			if (TestTrue(TEXT("A delete"), static_cast<bool>(Delete)))
			{
				TestEqualSensitive(TEXT("The delete returns the Verse path of the module"), Delete(), FString(TEXT("/VerseDeleteTest/Inline")));
				FString TextA;
				FString TextB;
				FFileHelper::LoadFileToString(TextA, *(PackageFolder / TEXT("a.verse")));
				FFileHelper::LoadFileToString(TextB, *(PackageFolder / TEXT("b.verse")));
				TestEqualSensitive(TEXT("The first file keeps its other class"), TextA, FString(TEXT("stone := class{}\n")));
				TestEqualSensitive(TEXT("The second file keeps its other class"), TextB, FString(TEXT("gravel := class{}\n")));
			}
		});

		It("Refuses an inline module declared only in a read-only package, with the read-only reason", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			const FString KitFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
				IFileManager::Get().DeleteDirectory(*KitFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The package folder exists"), IFileManager::Get().MakeDirectory(*PackageFolder, /*Tree=*/ true));
			TestTrue(TEXT("The folder of the read-only package exists"), IFileManager::Get().MakeDirectory(*KitFolder, /*Tree=*/ true));
			TestTrue(TEXT("The file of the read-only package"), FFileHelper::SaveStringToFile(TEXT("Helpers := module:\n    tool := class{}\n"), *(KitFolder / TEXT("kit.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = {
					FVersePackagePath{ .VersePath = TEXT("/VerseReadOnlyTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseReadOnlyTest") },
					FVersePackagePath{ .VersePath = TEXT("/VerseReadOnlyTest/Kit"), .bIsReadOnly = true, .DirPath = KitFolder, .Name = TEXT("Kit") },
				},
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};

			FText Reason;
			const FVerseEditItem Helpers{ .Kind = EVerseEditItemKind::InlineModule, .Name = TEXT("Helpers"), .VersePath = TEXT("/VerseReadOnlyTest/Kit/Helpers") };
			TestFalse(TEXT("No delete"), static_cast<bool>(FVerseCodeActions(FailedBuild).MakeDelete(Helpers, Reason)));
			const FText ReadOnlyReason = FText::Format(NSLOCTEXT("VerseCodeActions", "ReadOnlyDeclaration", "Cannot edit ``{0}``: it belongs to ``{1}``, which the project uses but cannot edit."),
				FText::FromString(TEXT("Helpers")), FText::FromString(TEXT("Kit")));
			TestEqualSensitive(TEXT("With the reason of the read-only package"), Reason.ToString(), ReadOnlyReason.ToString());
		});

		It("Refuses a class declared in two files", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The package folder exists"), IFileManager::Get().MakeDirectory(*PackageFolder, /*Tree=*/ true));
			TestTrue(TEXT("The first file"), FFileHelper::SaveStringToFile(TEXT("stone := class{}\n"), *(PackageFolder / TEXT("a.verse"))));
			TestTrue(TEXT("The second file"), FFileHelper::SaveStringToFile(TEXT("stone := class{}\n"), *(PackageFolder / TEXT("b.verse"))));
			const FVerseEditSources FailedBuild{
				.Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseDeleteTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseDeleteTest") } },
				.CodeModelState = EVerseCodeModelState::LastBuildFailed,
			};

			FText Reason;
			const FVerseEditItem Stone{ .Kind = EVerseEditItemKind::VerseDefinition, .Name = TEXT("stone"), .VersePath = TEXT("/VerseDeleteTest/stone") };
			TestFalse(TEXT("No delete"), static_cast<bool>(FVerseCodeActions(FailedBuild).MakeDelete(Stone, Reason)));
			TestFalse(TEXT("With a reason"), Reason.IsEmpty());
		});
	});

	Describe("FindRootOfDiskPath", [this]()
	{
		It("Takes the deepest root, a read-only one first", [this]()
		{
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/MyGame"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Content"), .Name = TEXT("MyGame") },
				FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = false, .DirPath = TEXT("/Project/Content/Kit"), .Name = TEXT("Kit") },
			};
			const TArray<FVersePackagePath> Plugins = {
				FVersePackagePath{ .VersePath = TEXT("/MyGame/Kit"), .bIsReadOnly = true, .DirPath = TEXT("/Project/Content/Kit"), .Name = TEXT("EpicKit") },
			};
			const FVersePackagePath* Root = FindRootOfDiskPath(TEXT("/Project/Content/Kit/Guns"), Packages, Plugins);
			if (TestNotNull(TEXT("A root holds the folder"), Root))
			{
				TestEqual(TEXT("The read-only plugin of the shared folder"), Root->Name, FString(TEXT("EpicKit")));
			}
			TestNull(TEXT("No root holds a folder outside them"), FindRootOfDiskPath(TEXT("/Other/Guns"), Packages, Plugins));
			TestTrue(TEXT("One folder with a slash at its end"), IsSameFolder(TEXT("/Project/Content/Kit/"), TEXT("/Project/Content/Kit")));
		});
	});

	Describe("CheckDiskEdit", [this]()
	{
		It("Lets the project edit a folder of an editable package with no link", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Guns/Ammo")), /*Tree=*/ true));
			const TArray<FVersePackagePath> Packages = { FVersePackagePath{ .VersePath = TEXT("/VerseEditTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseEditTest") } };
			const FDiskEditCheck Check = CheckDiskEdit(PackageFolder / TEXT("Guns"), EDiskEditScope::FolderTree, Packages, {});
			TestTrue(TEXT("No block"), Check.Block == EDiskEditBlock::None);
			TestTrue(TEXT("The package holds the folder"), Check.Root == &Packages[0]);
			TestTrue(TEXT("No package holds a folder outside it"), CheckDiskEdit(FPaths::GetPath(PackageFolder), EDiskEditScope::Path, Packages, {}).Block == EDiskEditBlock::NoRoot);
		});

		It("Refuses the delete of a folder which holds another package with an unrelated Verse path", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			const FString KitFolder = PackageFolder / TEXT("Guns/Kit");
			TestTrue(TEXT("The folder of the inner package exists"), IFileManager::Get().MakeDirectory(*KitFolder, /*Tree=*/ true));
			TestTrue(TEXT("A file of the inner package"), FFileHelper::SaveStringToFile(TEXT("kit := class{}\n"), *(KitFolder / TEXT("kit.verse"))));
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/VerseEditTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseEditTest") },
				FVersePackagePath{ .VersePath = TEXT("/Epic.com/Kit"), .bIsReadOnly = true, .DirPath = KitFolder, .Name = TEXT("EpicKit") },
			};
			const FDiskEditCheck Delete = CheckDiskEdit(PackageFolder / TEXT("Guns"), EDiskEditScope::Folder, Packages, {});
			TestTrue(TEXT("The delete of Guns holds the inner package"), Delete.Block == EDiskEditBlock::HoldsRoot);
			TestTrue(TEXT("With the inner package"), Delete.Root == &Packages[1]);
			TestTrue(TEXT("The folder alone is editable"), CheckDiskEdit(PackageFolder / TEXT("Guns"), EDiskEditScope::Path, Packages, {}).Block == EDiskEditBlock::None);
			TestTrue(TEXT("The file of the inner package is read-only"), CheckDiskEdit(KitFolder / TEXT("kit.verse"), EDiskEditScope::Path, Packages, {}).Block == EDiskEditBlock::ReadOnly);
		});

		It("Refuses a path through a junction in its package", [this]()
		{
#if PLATFORM_WINDOWS
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			const FString OtherFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			const FString JunctionFolder = PackageFolder / TEXT("Guns");
			ON_SCOPE_EXIT
			{
				// A junction goes with RemoveDirectory, which leaves the folder at its other end
				FPlatformFileManager::Get().GetPlatformFile().DeleteDirectory(*JunctionFolder);
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
				IFileManager::Get().DeleteDirectory(*OtherFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The package folder exists"), IFileManager::Get().MakeDirectory(*PackageFolder, /*Tree=*/ true));
			TestTrue(TEXT("The folder of the other package exists"), IFileManager::Get().MakeDirectory(*OtherFolder, /*Tree=*/ true));
			TestTrue(TEXT("A file of the other package"), FFileHelper::SaveStringToFile(TEXT("gun := class{}\n"), *(OtherFolder / TEXT("gun.verse"))));
			FString JunctionPath = JunctionFolder;
			FString TargetPath = FPaths::ConvertRelativePathToFull(OtherFolder);
			FPaths::MakePlatformFilename(JunctionPath);
			FPaths::MakePlatformFilename(TargetPath);
			int32 ReturnCode = -1;
			FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""), *JunctionPath, *TargetPath), &ReturnCode, nullptr, nullptr);
			if (ReturnCode != 0 || !IFileManager::Get().DirectoryExists(*JunctionFolder))
			{
				AddInfo(TEXT("mklink /J cannot make a junction on this disk, so the test of a junction does not run."));
				return;
			}
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/VerseEditTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseEditTest") },
				FVersePackagePath{ .VersePath = TEXT("/Epic.com/Guns"), .bIsReadOnly = true, .DirPath = OtherFolder, .Name = TEXT("EpicGuns") },
			};
			const FDiskEditCheck FileCheck = CheckDiskEdit(JunctionFolder / TEXT("gun.verse"), EDiskEditScope::Path, Packages, {});
			TestTrue(TEXT("A file through the junction is refused"), FileCheck.Block == EDiskEditBlock::Link);
			TestTrue(TEXT("With the junction as the link"), IsSameFolder(FileCheck.Path, JunctionFolder));
			TestTrue(TEXT("The delete of the package folder finds the junction below it"), CheckDiskEdit(PackageFolder, EDiskEditScope::FolderTree, Packages, {}).Block == EDiskEditBlock::Link);
#else
			AddInfo(TEXT("The test makes a junction, which only Windows has."));
#endif
		});

		It("Refuses a path of a read-only package whose folder is a junction into an editable package", [this]()
		{
#if PLATFORM_WINDOWS
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			const FString AliasFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			const FString WeaponsFolder = PackageFolder / TEXT("Weapons");
			ON_SCOPE_EXIT
			{
				// A junction goes with RemoveDirectory, which leaves the folder at its other end
				FPlatformFileManager::Get().GetPlatformFile().DeleteDirectory(*AliasFolder);
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Weapons exists"), IFileManager::Get().MakeDirectory(*WeaponsFolder, /*Tree=*/ true));
			TestTrue(TEXT("A file of Weapons"), FFileHelper::SaveStringToFile(TEXT("weapon := class{}\n"), *(WeaponsFolder / TEXT("weapon.verse"))));
			FString JunctionPath = AliasFolder;
			FString TargetPath = FPaths::ConvertRelativePathToFull(WeaponsFolder);
			FPaths::MakePlatformFilename(JunctionPath);
			FPaths::MakePlatformFilename(TargetPath);
			int32 ReturnCode = -1;
			FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""), *JunctionPath, *TargetPath), &ReturnCode, nullptr, nullptr);
			if (ReturnCode != 0 || !IFileManager::Get().DirectoryExists(*AliasFolder))
			{
				AddInfo(TEXT("mklink /J cannot make a junction on this disk, so the test of a junction does not run."));
				return;
			}
			const TArray<FVersePackagePath> Packages = {
				FVersePackagePath{ .VersePath = TEXT("/VerseEditTest"), .bIsReadOnly = false, .DirPath = PackageFolder, .Name = TEXT("VerseEditTest") },
				FVersePackagePath{ .VersePath = TEXT("/Epic.com/Weapons"), .bIsReadOnly = true, .DirPath = AliasFolder, .Name = TEXT("EpicWeapons") },
			};
			const FDiskEditCheck FileCheck = CheckDiskEdit(WeaponsFolder / TEXT("weapon.verse"), EDiskEditScope::Path, Packages, {});
			TestTrue(TEXT("A file of the editable package is refused"), FileCheck.Block == EDiskEditBlock::ReadOnly);
			TestTrue(TEXT("With the read-only package as its root"), FileCheck.Root == &Packages[1]);
			const FDiskEditCheck FolderCheck = CheckDiskEdit(PackageFolder, EDiskEditScope::FolderTree, Packages, {});
			TestTrue(TEXT("The delete of the editable package folder holds the read-only package"), FolderCheck.Block == EDiskEditBlock::HoldsRoot);
			TestTrue(TEXT("With the read-only package"), FolderCheck.Root == &Packages[1]);
#else
			AddInfo(TEXT("The test makes a junction, which only Windows has."));
#endif
		});
	});

	Describe("IsAtOrBelowVersePath", [this]()
	{
		It("Ignores the spaces and the slash at the end of both paths", [this]()
		{
			TestTrue(TEXT("A path with a space at its end"), IsAtOrBelowVersePath(TEXT("/MyGame/Kit "), TEXT("/MyGame/Kit")));
			TestTrue(TEXT("A prefix with a slash at its end"), IsAtOrBelowVersePath(TEXT("/MyGame/Kit/Guns"), TEXT("/MyGame/Kit/")));
			TestTrue(TEXT("The same path"), IsSameVersePath(TEXT("/MyGame/Kit/"), TEXT("/MyGame/Kit ")));
			TestFalse(TEXT("A sibling with a longer name"), IsAtOrBelowVersePath(TEXT("/MyGame/KitB"), TEXT("/MyGame/Kit")));
		});
	});

	Describe("HoldsLegacyModuleFilesOnDisk", [this]()
	{
		It("Finds a .vmodule file in any folder of the package, also in a sibling folder", [this]()
		{
			const FString PackageFolder = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("VerseEditTest"));
			ON_SCOPE_EXIT
			{
				IFileManager::Get().DeleteDirectory(*PackageFolder, /*RequireExists=*/ false, /*Tree=*/ true);
			};
			TestTrue(TEXT("The folder Guns exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Shooter/Guns")), /*Tree=*/ true));
			TestTrue(TEXT("The folder Props exists"), IFileManager::Get().MakeDirectory(*(PackageFolder / TEXT("Props")), /*Tree=*/ true));
			TestTrue(TEXT("A .verse file"), FFileHelper::SaveStringToFile(TEXT("gun := class{}\n"), *(PackageFolder / TEXT("Shooter/Guns/gun.verse"))));
			TestFalse(TEXT("No .vmodule file in the package"), HoldsLegacyModuleFilesOnDisk(PackageFolder));
			// A .vmodule file in the sibling folder Props can rename Props to the module of another folder
			TestTrue(TEXT("The .vmodule file of the folder Props"), FFileHelper::SaveStringToFile(FString(), *(PackageFolder / TEXT("Props/Guns.vmodule"))));
			TestTrue(TEXT("A .vmodule file in a sibling folder of Shooter"), HoldsLegacyModuleFilesOnDisk(PackageFolder));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
