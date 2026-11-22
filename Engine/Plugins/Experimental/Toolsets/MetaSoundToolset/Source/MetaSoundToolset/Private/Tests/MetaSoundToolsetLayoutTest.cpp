// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "MetaSoundToolsetLayout.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateInput.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MetaSoundToolset::Layout::Test
{
	namespace LayoutTestPrivate
	{
		FLayoutNode MakeNode(int32 Height = 120)
		{
			FLayoutNode Node;
			Node.Size = FIntPoint(240, Height);
			return Node;
		}

		void Connect(FLayoutInput& Input, int32 From, int32 FromPin, int32 To, int32 ToPin)
		{
			Input.Edges.Add({ From, FromPin, To, ToPin });
		}

		/**
		 * A hidden graph input feeds two oscillators, a mixer, a tall filter and a stereo panner whose
		 * outputs are stored Right first, the order the source interface declares them.
		 */
		namespace Stereo
		{
			constexpr int32 HiddenInput = 0;
			constexpr int32 OscA = 1;
			constexpr int32 OscB = 2;
			constexpr int32 Mixer = 3;
			constexpr int32 Filter = 4;
			constexpr int32 Panner = 5;
			constexpr int32 OutRight = 6;
			constexpr int32 OutLeft = 7;
		}

		FLayoutInput MakeStereoGraph()
		{
			using namespace Stereo;
			FLayoutInput Input;
			FLayoutNode Hidden = MakeNode();
			Hidden.bDrawn = false;
			Hidden.bInput = true;
			Hidden.Location = FIntPoint(-1000, -1000);
			Input.Nodes.Add(Hidden);
			Input.Nodes.Add(MakeNode());
			Input.Nodes.Add(MakeNode());
			Input.Nodes.Add(MakeNode());
			Input.Nodes.Add(MakeNode(380));
			Input.Nodes.Add(MakeNode());
			for (const TCHAR* OutputName : { TEXT("Out Right"), TEXT("Out Left") })
			{
				FLayoutNode Out = MakeNode(80);
				Out.bOutput = true;
				Out.Name = FName(OutputName);
				Input.Nodes.Add(Out);
			}

			Connect(Input, HiddenInput, 0, OscA, 0);
			Connect(Input, HiddenInput, 0, OscB, 0);
			Connect(Input, OscA, 0, Mixer, 0);
			Connect(Input, OscB, 0, Mixer, 1);
			Connect(Input, Mixer, 0, Filter, 0);
			Connect(Input, Filter, 0, Panner, 0);
			Connect(Input, Panner, 1, OutRight, 0);
			Connect(Input, Panner, 0, OutLeft, 0);
			return Input;
		}

		FIntRect RectOf(const FLayoutInput& Input, const FLayoutResult& Result, int32 Index)
		{
			const FIntPoint* Moved = Result.NodeLocations.Find(Index);
			const FIntPoint At = Moved ? *Moved : Input.Nodes[Index].Location.Get(FIntPoint::ZeroValue);
			return FIntRect(At, At + Input.Nodes[Index].Size);
		}

		bool Overlap(const FIntRect& A, const FIntRect& B)
		{
			return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
		}

		bool AnyDrawnOverlap(const FLayoutInput& Input, const FLayoutResult& Result)
		{
			for (int32 A = 0; A < Input.Nodes.Num(); ++A)
			{
				for (int32 B = A + 1; B < Input.Nodes.Num(); ++B)
				{
					if (Input.Nodes[A].bDrawn && Input.Nodes[B].bDrawn
						&& Overlap(RectOf(Input, Result, A), RectOf(Input, Result, B)))
					{
						return true;
					}
				}
			}
			return false;
		}

		// Stores a result back into the snapshot, as writing it to the document would.
		void Apply(FLayoutInput& Input, const FLayoutResult& Result)
		{
			for (const TPair<int32, FIntPoint>& Pair : Result.NodeLocations)
			{
				Input.Nodes[Pair.Key].Location = Pair.Value;
			}
			for (const TPair<int32, FIntRect>& Pair : Result.CommentRects)
			{
				Input.Comments[Pair.Key].Position = Pair.Value.Min;
				Input.Comments[Pair.Key].Size = Pair.Value.Size();
			}
		}

		EMetasoundFrontendClassType TypeOf(const FMetaSoundFrontendDocumentBuilder& DocBuilder, const FMetasoundFrontendNode& Node)
		{
			const FMetasoundFrontendClass* Class = DocBuilder.FindDependency(Node.ClassID);
			return Class ? Class->Metadata.GetType() : EMetasoundFrontendClassType::Invalid;
		}

		bool IsInputTemplate(const FMetaSoundFrontendDocumentBuilder& DocBuilder, const FMetasoundFrontendNode& Node)
		{
			const FMetasoundFrontendClass* Class = DocBuilder.FindDependency(Node.ClassID);
			return Class && Class->Metadata.GetClassName() == Metasound::Frontend::FInputNodeTemplate::ClassName;
		}

		TMap<FGuid, TMap<FGuid, FVector2D>> ReadLocations(const FMetaSoundFrontendDocumentBuilder& DocBuilder)
		{
			TMap<FGuid, TMap<FGuid, FVector2D>> Locations;
			const FMetasoundFrontendGraph* Graph = DocBuilder.GetConstDocumentChecked().RootGraph.FindConstGraph(DocBuilder.GetBuildPageID());
			if (Graph)
			{
				for (const FMetasoundFrontendNode& Node : Graph->Nodes)
				{
					Locations.Add(Node.GetID(), Node.Style.Display.Locations);
				}
			}
			return Locations;
		}

		UMetaSoundSourceBuilder* MakeStereoSourceBuilder(FName Name)
		{
			FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
			FMetaSoundBuilderNodeInputHandle OnFinishedInput;
			TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundSourceBuilder* Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
				Name, OnPlayOutput, OnFinishedInput, AudioOutInputs, Result, EMetaSoundOutputAudioFormat::Stereo);
			if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
			{
				return nullptr;
			}
			Builder->ConnectNodes(OnPlayOutput, OnFinishedInput, Result);
			return Result == EMetaSoundBuilderResult::Succeeded ? Builder : nullptr;
		}
	} // namespace LayoutTestPrivate

	using namespace LayoutTestPrivate;

	TEST_CLASS_WITH_FLAGS(MetaSoundToolsetLayoutTest, "Audio.MetaSoundToolset.Layout",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	{
		TEST_METHOD(FullLayoutPlacesDrawnNodesWithoutOverlapAndOutputsInPinOrder)
		{
			using namespace Stereo;
			const FLayoutInput Input = MakeStereoGraph();
			const FLayoutResult Result = ComputeLayout(Input);

			ASSERT_THAT(IsFalse(Result.NodeLocations.Contains(HiddenInput)));
			for (int32 Index = OscA; Index <= OutLeft; ++Index)
			{
				ASSERT_THAT(IsTrue(Result.NodeLocations.Contains(Index)));
			}
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, Result)));

			// Left and Right leave the panner from pins 0 and 1, so Left must sit above Right.
			ASSERT_THAT(IsTrue(Result.NodeLocations[OutLeft].Y < Result.NodeLocations[OutRight].Y));

			// Signal flows left to right.
			ASSERT_THAT(IsTrue(Result.NodeLocations[OscA].X < Result.NodeLocations[Mixer].X));
			ASSERT_THAT(IsTrue(Result.NodeLocations[Filter].X < Result.NodeLocations[Panner].X));
			ASSERT_THAT(IsTrue(Result.NodeLocations[Panner].X < Result.NodeLocations[OutLeft].X));
		}

		TEST_METHOD(FullLayoutIsDeterministicAndStableWhenRepeated)
		{
			FLayoutInput Input = MakeStereoGraph();
			const FLayoutResult First = ComputeLayout(Input);
			const FLayoutResult Again = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(First.NodeLocations.OrderIndependentCompareEqual(Again.NodeLocations)));

			// Laying out a laid-out graph changes nothing.
			Apply(Input, First);
			const FLayoutResult Second = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(First.NodeLocations.OrderIndependentCompareEqual(Second.NodeLocations)));
		}

		TEST_METHOD(CommentBoxesStayFilledAndAreRefitAroundTheirMembers)
		{
			using namespace Stereo;
			FLayoutInput Input = MakeStereoGraph();

			// An authored arrangement: sources in one box, the output stage in another, nested in a third.
			const TMap<int32, FIntPoint> Authored = {
				{ OscA, FIntPoint(0, 0) }, { OscB, FIntPoint(0, 300) }, { Mixer, FIntPoint(400, 150) },
				{ Filter, FIntPoint(900, 0) }, { Panner, FIntPoint(1300, 0) },
				{ OutRight, FIntPoint(1700, 200) }, { OutLeft, FIntPoint(1700, 0) } };
			for (const TPair<int32, FIntPoint>& Pair : Authored)
			{
				Input.Nodes[Pair.Key].Location = Pair.Value;
			}
			Input.Comments.Add({ FIntPoint(-50, -80), FIntPoint(800, 600) });   // 0: OscA, OscB, Mixer
			Input.Comments.Add({ FIntPoint(1250, -80), FIntPoint(800, 400) });  // 1: Panner, outputs
			Input.Comments.Add({ FIntPoint(-100, -200), FIntPoint(2300, 900) }); // 2: wraps both, owns Filter

			const FLayoutResult Result = ComputeLayout(Input);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, Result)));
			ASSERT_THAT(AreEqual(3, Result.CommentRects.Num()));

			auto Inside = [&Input, &Result](int32 Node, int32 Box)
			{
				const FIntRect Rect = RectOf(Input, Result, Node);
				const FIntRect& Outer = Result.CommentRects[Box];
				return Outer.Min.X <= Rect.Min.X && Outer.Min.Y <= Rect.Min.Y && Outer.Max.X >= Rect.Max.X && Outer.Max.Y >= Rect.Max.Y;
			};
			for (const int32 Node : { OscA, OscB, Mixer })
			{
				ASSERT_THAT(IsTrue(Inside(Node, 0)));
				ASSERT_THAT(IsFalse(Inside(Node, 1)));
			}
			for (const int32 Node : { Panner, OutRight, OutLeft })
			{
				ASSERT_THAT(IsTrue(Inside(Node, 1)));
				ASSERT_THAT(IsFalse(Inside(Node, 0)));
			}
			ASSERT_THAT(IsFalse(Inside(Filter, 0)));
			ASSERT_THAT(IsFalse(Inside(Filter, 1)));
			for (int32 Node = OscA; Node <= OutLeft; ++Node)
			{
				ASSERT_THAT(IsTrue(Inside(Node, 2)));
			}
			ASSERT_THAT(IsFalse(Overlap(Result.CommentRects[0], Result.CommentRects[1])));

			// Each box still holds the same members, so laying out the result again changes nothing.
			Apply(Input, Result);
			const FLayoutResult Again = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(Result.NodeLocations.OrderIndependentCompareEqual(Again.NodeLocations)));
			ASSERT_THAT(IsTrue(Result.CommentRects.OrderIndependentCompareEqual(Again.CommentRects)));
		}

		TEST_METHOD(OutputsInsideCommentBoxesKeepPinOrder)
		{
			using namespace Stereo;
			auto LeftAboveRight = [](const FLayoutResult& Result)
			{
				return Result.NodeLocations[OutLeft].Y < Result.NodeLocations[OutRight].Y;
			};

			// Out Left alone in a box, Out Right outside it.
			FLayoutInput OneBoxed = MakeStereoGraph();
			OneBoxed.Nodes[OutRight].Location = FIntPoint(1700, 0);
			OneBoxed.Nodes[OutLeft].Location = FIntPoint(1700, 400);
			OneBoxed.Comments.Add({ FIntPoint(1650, 330), FIntPoint(300, 200) });
			const FLayoutResult OneBoxedResult = ComputeLayout(OneBoxed);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(OneBoxed, OneBoxedResult)));
			ASSERT_THAT(IsTrue(LeftAboveRight(OneBoxedResult)));

			// Each output in a box of its own.
			FLayoutInput BothBoxed = OneBoxed;
			BothBoxed.Comments.Add({ FIntPoint(1650, -70), FIntPoint(300, 200) });
			const FLayoutResult BothBoxedResult = ComputeLayout(BothBoxed);
			ASSERT_THAT(AreEqual(2, BothBoxedResult.CommentRects.Num()));
			ASSERT_THAT(IsTrue(LeftAboveRight(BothBoxedResult)));
		}

		TEST_METHOD(OutputsFedBySeparateSourcesStackByOutputNotDocumentOrder)
		{
			using namespace Stereo;
			// The Right chain's source comes first in the document: OscA feeds Out Right, OscB feeds Out Left.
			FLayoutInput Input = MakeStereoGraph();
			Input.Edges.RemoveAll([](const FLayoutEdge& Edge) { return Edge.ToNode == OutRight || Edge.ToNode == OutLeft; });
			Connect(Input, OscA, 0, OutRight, 0);
			Connect(Input, OscB, 0, OutLeft, 0);

			const FLayoutResult Result = ComputeLayout(Input);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, Result)));
			ASSERT_THAT(IsTrue(Result.NodeLocations[OutLeft].Y < Result.NodeLocations[OutRight].Y));

			// Out Left fed by a five-input mixer, whose re-centering moves it down past the row Out Right is seeded on.
			FLayoutInput FanIn = MakeStereoGraph();
			FanIn.Edges.RemoveAll([](const FLayoutEdge& Edge) { return Edge.ToNode == OutRight || Edge.ToNode == OutLeft; });
			const int32 BigMixer = FanIn.Nodes.Add(MakeNode());
			for (int32 Pin = 0; Pin < 5; ++Pin)
			{
				Connect(FanIn, FanIn.Nodes.Add(MakeNode()), 0, BigMixer, Pin);
			}
			Connect(FanIn, BigMixer, 0, OutLeft, 0);
			Connect(FanIn, Panner, 0, OutRight, 0);
			const FLayoutResult FanInResult = ComputeLayout(FanIn);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(FanIn, FanInResult)));
			ASSERT_THAT(IsTrue(FanInResult.NodeLocations[OutLeft].Y < FanInResult.NodeLocations[OutRight].Y));
		}

		TEST_METHOD(BoxFramingNothingGainsNoMembersOnRepeat)
		{
			// An empty box over the origin, where the layout would otherwise start.
			FLayoutInput Input = MakeStereoGraph();
			Input.Comments.Add({ FIntPoint(-10, -10), FIntPoint(4000, 400) });
			const FLayoutResult First = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(First.CommentRects.IsEmpty()));
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, First)));
			for (const TPair<int32, FIntPoint>& Pair : First.NodeLocations)
			{
				ASSERT_THAT(IsTrue(Pair.Value.Y > 390));
			}

			Apply(Input, First);
			const FLayoutResult Second = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(Second.CommentRects.IsEmpty()));
			ASSERT_THAT(IsTrue(First.NodeLocations.OrderIndependentCompareEqual(Second.NodeLocations)));
		}

		TEST_METHOD(EmptyBoxNestedInAFilledBoxMovesWithIt)
		{
			using namespace Stereo;
			FLayoutInput Input = MakeStereoGraph();
			Input.Nodes[OscA].Location = FIntPoint(0, 0);
			Input.Nodes[OscB].Location = FIntPoint(0, 300);
			Input.Nodes[Mixer].Location = FIntPoint(400, 150);
			const int32 Parent = Input.Comments.Add({ FIntPoint(-50, -80), FIntPoint(800, 600) });
			const int32 Empty = Input.Comments.Add({ FIntPoint(100, 420), FIntPoint(200, 80) });
			const int32 EmptyInEmpty = Input.Comments.Add({ FIntPoint(120, 440), FIntPoint(50, 30) });

			const FLayoutResult Result = ComputeLayout(Input);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, Result)));
			ASSERT_THAT(IsTrue(Result.CommentRects.Contains(Parent)));
			ASSERT_THAT(IsTrue(Result.CommentRects.Contains(Empty)));
			const FIntRect& ParentRect = Result.CommentRects[Parent];
			const FIntRect& EmptyRect = Result.CommentRects[Empty];
			ASSERT_THAT(IsTrue(EmptyRect.Size() == Input.Comments[Empty].Size));
			ASSERT_THAT(IsTrue(ParentRect.Min.X <= EmptyRect.Min.X && ParentRect.Min.Y <= EmptyRect.Min.Y
				&& ParentRect.Max.X >= EmptyRect.Max.X && ParentRect.Max.Y >= EmptyRect.Max.Y));
			for (int32 Node = OscA; Node <= OutLeft; ++Node)
			{
				ASSERT_THAT(IsFalse(Overlap(RectOf(Input, Result, Node), EmptyRect)));
			}
			// A box nested in the empty one keeps its place inside it.
			ASSERT_THAT(IsTrue(Result.CommentRects.Contains(EmptyInEmpty)));
			ASSERT_THAT(IsTrue(Result.CommentRects[EmptyInEmpty].Min - EmptyRect.Min == FIntPoint(20, 20)));
			ASSERT_THAT(IsTrue(Result.CommentRects[EmptyInEmpty].Size() == Input.Comments[EmptyInEmpty].Size));

			// The empty box gains no members, so laying out the result again changes nothing.
			Apply(Input, Result);
			const FLayoutResult Again = ComputeLayout(Input);
			ASSERT_THAT(IsTrue(Result.NodeLocations.OrderIndependentCompareEqual(Again.NodeLocations)));
			ASSERT_THAT(IsTrue(Result.CommentRects.OrderIndependentCompareEqual(Again.CommentRects)));
		}

		TEST_METHOD(IdenticalCommentBoxesBothFollowTheirNode)
		{
			using namespace Stereo;
			FLayoutInput Input = MakeStereoGraph();
			Input.Nodes[OscA].Location = FIntPoint(0, 0);
			for (int32 Copy = 0; Copy < 3; ++Copy)
			{
				Input.Comments.Add({ FIntPoint(-50, -80), FIntPoint(400, 300) });
			}

			const FLayoutResult Result = ComputeLayout(Input);
			ASSERT_THAT(AreEqual(3, Result.CommentRects.Num()));
			const FIntRect Node = RectOf(Input, Result, OscA);
			for (const TPair<int32, FIntRect>& Pair : Result.CommentRects)
			{
				const FIntRect& Box = Pair.Value;
				ASSERT_THAT(IsTrue(Box.Min.X <= Node.Min.X && Box.Min.Y <= Node.Min.Y && Box.Max.X >= Node.Max.X && Box.Max.Y >= Node.Max.Y));
			}
		}

		TEST_METHOD(BuilderLayoutPositionsEveryDrawnNodeIncludingInputsWithoutTemplates)
		{
			UMetaSoundSourceBuilder* Builder = MakeStereoSourceBuilder("MetaSoundToolsetLayoutTest");
			ASSERT_THAT(IsNotNull(Builder));

			const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
			const TMap<FGuid, TMap<FGuid, FVector2D>> Before = ReadLocations(DocBuilder);

			int32 Positioned = 0;
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));
			ASSERT_THAT(IsTrue(Positioned > 0));
			const TMap<FGuid, TMap<FGuid, FVector2D>> After = ReadLocations(DocBuilder);

			// A builder graph has no input templates yet, so its input nodes are laid out in their place.
			const FMetasoundFrontendGraph* Graph = DocBuilder.GetConstDocumentChecked().RootGraph.FindConstGraph(DocBuilder.GetBuildPageID());
			ASSERT_THAT(IsNotNull(Graph));
			int32 InputsPositioned = 0;
			for (const FMetasoundFrontendNode& Node : Graph->Nodes)
			{
				const TMap<FGuid, FVector2D>& Was = Before.FindChecked(Node.GetID());
				const TMap<FGuid, FVector2D>& Now = After.FindChecked(Node.GetID());
				const EMetasoundFrontendClassType Type = TypeOf(DocBuilder, Node);
				if (Type == EMetasoundFrontendClassType::Variable)
				{
					ASSERT_THAT(IsTrue(Was.OrderIndependentCompareEqual(Now)));
				}
				else
				{
					ASSERT_THAT(IsFalse(Now.IsEmpty()));
					InputsPositioned += Type == EMetasoundFrontendClassType::Input ? 1 : 0;
				}

				// Display order reorders a node's pins and drops none.
				TArray<const FMetasoundFrontendVertex*> Inputs;
				TArray<const FMetasoundFrontendVertex*> Outputs;
				Library::GetNodeVerticesInDisplayOrder(DocBuilder, Node, DocBuilder.FindDependency(Node.ClassID), DocBuilder.GetBuildPageID(), Inputs, Outputs);
				ASSERT_THAT(AreEqual(Node.Interface.Inputs.Num(), Inputs.Num()));
				ASSERT_THAT(AreEqual(Node.Interface.Outputs.Num(), Outputs.Num()));
			}
			ASSERT_THAT(IsTrue(InputsPositioned > 0));

			// A second run over its own result changes nothing.
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));
			const TMap<FGuid, TMap<FGuid, FVector2D>> Again = ReadLocations(DocBuilder);
			for (const TPair<FGuid, TMap<FGuid, FVector2D>>& Pair : After)
			{
				ASSERT_THAT(IsTrue(Pair.Value.OrderIndependentCompareEqual(Again.FindChecked(Pair.Key))));
			}
		}

		TEST_METHOD(InputTemplatesLandLeftOfTheNodesTheyFeed)
		{
			UMetaSoundSourceBuilder* Builder = MakeStereoSourceBuilder("MetaSoundToolsetLayoutInputTemplateTest");
			ASSERT_THAT(IsNotNull(Builder));

			// A graph input wired to a node, as a builder leaves it: no input template yet.
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			FMetasoundFrontendLiteral Frequency;
			Frequency.Set(440.0f);
			const FMetaSoundBuilderNodeOutputHandle FrequencyInput = Builder->AddGraphInputNode("Frequency", "Float", Frequency, Result);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			const FMetasoundFrontendClassName SineClass(TEXT("UE"), TEXT("Sine"), TEXT("Audio"));
			const FMetaSoundNodeHandle Sine = Builder->AddNodeByClassName(SineClass, Result, Library::GetHighestClassVersion(SineClass).Major);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			const FMetaSoundBuilderNodeInputHandle SineFrequency = Builder->FindNodeInputByName(Sine, "Frequency", Result);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			Builder->ConnectNodes(FrequencyInput, SineFrequency, Result);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

			int32 Positioned = 0;
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));

			// The step building an asset runs next (UMetaSoundEditorSubsystem::BuildToAsset): a template per
			// input, where the input node stands.
			Builder->InjectInputTemplateNodes(/*bForceNodeCreation*/ true, Result);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

			const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
			const FMetasoundFrontendGraph* Graph = DocBuilder.GetConstDocumentChecked().RootGraph.FindConstGraph(DocBuilder.GetBuildPageID());
			ASSERT_THAT(IsNotNull(Graph));
			const TMap<FGuid, TMap<FGuid, FVector2D>> Located = ReadLocations(DocBuilder);
			int32 TemplatesChecked = 0;
			for (const FMetasoundFrontendEdge& Edge : Graph->Edges)
			{
				const FMetasoundFrontendNode* Template = DocBuilder.FindNode(Edge.FromNodeID);
				if (!Template || !IsInputTemplate(DocBuilder, *Template))
				{
					continue;
				}
				const TMap<FGuid, FVector2D>& TemplateAt = Located.FindChecked(Edge.FromNodeID);
				const TMap<FGuid, FVector2D>& ConsumerAt = Located.FindChecked(Edge.ToNodeID);
				ASSERT_THAT(IsFalse(TemplateAt.IsEmpty()));
				ASSERT_THAT(IsFalse(ConsumerAt.IsEmpty()));
				const FIntPoint TemplateSize = EstimateNodeSize(DocBuilder, *Template, DocBuilder.FindDependency(Template->ClassID), TSet<FGuid>());
				ASSERT_THAT(IsTrue(TemplateAt.CreateConstIterator()->Value.X + TemplateSize.X <= ConsumerAt.CreateConstIterator()->Value.X));
				++TemplatesChecked;
			}
			// On Play feeding On Finished, and Frequency feeding the oscillator.
			ASSERT_THAT(IsTrue(TemplatesChecked >= 2));

			// With templates standing in for them, the input nodes are left where they are.
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));
			const TMap<FGuid, TMap<FGuid, FVector2D>> Again = ReadLocations(DocBuilder);
			for (const FMetasoundFrontendNode& Node : Graph->Nodes)
			{
				if (TypeOf(DocBuilder, Node) == EMetasoundFrontendClassType::Input)
				{
					ASSERT_THAT(IsTrue(Located.FindChecked(Node.GetID()).OrderIndependentCompareEqual(Again.FindChecked(Node.GetID()))));
				}
			}
		}

		TEST_METHOD(LongInputNamesWidenTheirInputTemplates)
		{
			UMetaSoundSourceBuilder* Builder = MakeStereoSourceBuilder("MetaSoundToolsetLayoutInputNameTest");
			ASSERT_THAT(IsNotNull(Builder));

			const FName ShortName = "Pitch";
			const FName LongName = "Granular Spray Density Modulation Amount Long Tail Extra";
			const FMetasoundFrontendClassName SineClass(TEXT("UE"), TEXT("Sine"), TEXT("Audio"));
			for (const FName InputName : { ShortName, LongName })
			{
				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				FMetasoundFrontendLiteral Frequency;
				Frequency.Set(440.0f);
				const FMetaSoundBuilderNodeOutputHandle Input = Builder->AddGraphInputNode(InputName, "Float", Frequency, Result);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
				const FMetaSoundNodeHandle Sine = Builder->AddNodeByClassName(SineClass, Result, Library::GetHighestClassVersion(SineClass).Major);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
				const FMetaSoundBuilderNodeInputHandle SineFrequency = Builder->FindNodeInputByName(Sine, "Frequency", Result);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
				Builder->ConnectNodes(Input, SineFrequency, Result);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			}

			const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
			auto SizeOf = [&DocBuilder](const FMetasoundFrontendNode& Node)
			{
				return EstimateNodeSize(DocBuilder, Node, DocBuilder.FindDependency(Node.ClassID), TSet<FGuid>());
			};
			const FMetasoundFrontendNode* ShortInput = DocBuilder.FindGraphInputNode(ShortName);
			const FMetasoundFrontendNode* LongInput = DocBuilder.FindGraphInputNode(LongName);
			ASSERT_THAT(IsNotNull(ShortInput));
			ASSERT_THAT(IsNotNull(LongInput));
			const FGuid LongInputID = LongInput->GetID();
			const FIntPoint ShortInputSize = SizeOf(*ShortInput);
			const FIntPoint LongInputSize = SizeOf(*LongInput);
			ASSERT_THAT(IsTrue(LongInputSize.X > ShortInputSize.X));

			int32 Positioned = 0;
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			Builder->InjectInputTemplateNodes(/*bForceNodeCreation*/ true, Result);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));

			// Each template is sized as its input node was, and fits left of the node it feeds.
			const FMetasoundFrontendGraph* Graph = DocBuilder.GetConstDocumentChecked().RootGraph.FindConstGraph(DocBuilder.GetBuildPageID());
			ASSERT_THAT(IsNotNull(Graph));
			const TMap<FGuid, TMap<FGuid, FVector2D>> Located = ReadLocations(DocBuilder);
			int32 TemplatesChecked = 0;
			for (const FMetasoundFrontendEdge& Edge : Graph->Edges)
			{
				const FMetasoundFrontendNode* Template = DocBuilder.FindNode(Edge.FromNodeID);
				const FMetasoundFrontendNode* Consumer = DocBuilder.FindNode(Edge.ToNodeID);
				if (!Template || !Consumer || !IsInputTemplate(DocBuilder, *Template) || TypeOf(DocBuilder, *Consumer) != EMetasoundFrontendClassType::External)
				{
					continue;
				}
				const FMetasoundFrontendNode* FedBy = nullptr;
				DocBuilder.FindNodeOutputConnectedToNodeInput(Template->GetID(), Template->Interface.Inputs.Last().VertexID, &FedBy);
				ASSERT_THAT(IsNotNull(FedBy));
				const FIntPoint TemplateSize = SizeOf(*Template);
				ASSERT_THAT(IsTrue(TemplateSize == (FedBy->GetID() == LongInputID ? LongInputSize : ShortInputSize)));
				const TMap<FGuid, FVector2D>& TemplateAt = Located.FindChecked(Template->GetID());
				const TMap<FGuid, FVector2D>& ConsumerAt = Located.FindChecked(Consumer->GetID());
				ASSERT_THAT(IsFalse(TemplateAt.IsEmpty()));
				ASSERT_THAT(IsFalse(ConsumerAt.IsEmpty()));
				ASSERT_THAT(IsTrue(TemplateAt.CreateConstIterator()->Value.X + TemplateSize.X <= ConsumerAt.CreateConstIterator()->Value.X));
				++TemplatesChecked;
			}
			ASSERT_THAT(AreEqual(2, TemplatesChecked));
		}

		TEST_METHOD(LongVariableNamesWidenTheirGetAndSetNodes)
		{
			UMetaSoundSourceBuilder* Builder = MakeStereoSourceBuilder("MetaSoundToolsetLayoutVariableNameTest");
			ASSERT_THAT(IsNotNull(Builder));

			const FName ShortName = "Gain";
			const FName LongName = "Granular Spray Density Modulation Amount";
			TMap<FName, FGuid> GetNodes;
			TMap<FName, FGuid> SetNodes;
			for (const FName VariableName : { ShortName, LongName })
			{
				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				FMetasoundFrontendLiteral Default;
				Default.Set(1.0f);
				Builder->AddGraphVariable(VariableName, "Float", Default, Result);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
				GetNodes.Add(VariableName, Builder->AddGraphVariableGetNode(VariableName, Result).NodeID);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
				SetNodes.Add(VariableName, Builder->AddGraphVariableSetNode(VariableName, Result).NodeID);
				ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			}

			const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
			auto SizeOf = [&DocBuilder](const FGuid& NodeID)
			{
				const FMetasoundFrontendNode* Node = DocBuilder.FindNode(NodeID);
				return Node ? EstimateNodeSize(DocBuilder, *Node, DocBuilder.FindDependency(Node->ClassID), TSet<FGuid>()) : FIntPoint::ZeroValue;
			};
			const FIntPoint ShortGet = SizeOf(GetNodes[ShortName]);
			const FIntPoint ShortSet = SizeOf(SetNodes[ShortName]);
			const FIntPoint LongGet = SizeOf(GetNodes[LongName]);
			const FIntPoint LongSet = SizeOf(SetNodes[LongName]);

			// A short name fits the base width; a long one widens both, the set node more.
			ASSERT_THAT(IsTrue(ShortGet.X > 0 && ShortGet == ShortSet));
			ASSERT_THAT(IsTrue(LongGet.X > ShortGet.X));
			ASSERT_THAT(IsTrue(LongSet.X > LongGet.X));
			ASSERT_THAT(AreEqual(ShortGet.Y, LongSet.Y));
		}

		TEST_METHOD(DanglingNodesNeverShareTheirProducersColumn)
		{
			using namespace Stereo;
			// A Multiply fed by a Saw and feeding nothing, the Multiply first in the document.
			FLayoutInput Input = MakeStereoGraph();
			const int32 Multiply = Input.Nodes.Add(MakeNode());
			const int32 Saw = Input.Nodes.Add(MakeNode());
			Connect(Input, Saw, 0, Multiply, 0);
			const FLayoutResult Result = ComputeLayout(Input);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Input, Result)));
			ASSERT_THAT(IsTrue(RectOf(Input, Result, Saw).Max.X <= RectOf(Input, Result, Multiply).Min.X));

			// Fed by producers at different depths: right of both, not just of the deeper one.
			FLayoutInput TwoDepths = MakeStereoGraph();
			const int32 TwoDepthsMeter = TwoDepths.Nodes.Add(MakeNode());
			Connect(TwoDepths, OscA, 0, TwoDepthsMeter, 0);
			Connect(TwoDepths, Filter, 0, TwoDepthsMeter, 1);
			const FLayoutResult TwoDepthsResult = ComputeLayout(TwoDepths);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(TwoDepths, TwoDepthsResult)));
			ASSERT_THAT(IsTrue(RectOf(TwoDepths, TwoDepthsResult, OscA).Max.X <= RectOf(TwoDepths, TwoDepthsResult, TwoDepthsMeter).Min.X));
			ASSERT_THAT(IsTrue(RectOf(TwoDepths, TwoDepthsResult, Filter).Max.X <= RectOf(TwoDepths, TwoDepthsResult, TwoDepthsMeter).Min.X));

			// Fed from the output column, here a box holding the outputs and their panner: right of it.
			FLayoutInput Boxed = MakeStereoGraph();
			Boxed.Nodes[Panner].Location = FIntPoint(1300, 0);
			Boxed.Nodes[OutLeft].Location = FIntPoint(1700, 0);
			Boxed.Nodes[OutRight].Location = FIntPoint(1700, 200);
			Boxed.Comments.Add({ FIntPoint(1250, -80), FIntPoint(800, 400) });
			const int32 Meter = Boxed.Nodes.Add(MakeNode());
			Connect(Boxed, Panner, 0, Meter, 0);
			const FLayoutResult BoxedResult = ComputeLayout(Boxed);
			ASSERT_THAT(IsFalse(AnyDrawnOverlap(Boxed, BoxedResult)));
			ASSERT_THAT(AreEqual(1, BoxedResult.CommentRects.Num()));
			ASSERT_THAT(IsTrue(BoxedResult.CommentRects[0].Max.X <= RectOf(Boxed, BoxedResult, Meter).Min.X));
		}

		TEST_METHOD(PlaceUnpositionedNodesPlacesNewNodesAndMovesNothingElse)
		{
			UMetaSoundSourceBuilder* Builder = MakeStereoSourceBuilder("MetaSoundToolsetLayoutIncrementalTest");
			ASSERT_THAT(IsNotNull(Builder));

			int32 Positioned = 0;
			ASSERT_THAT(IsTrue(Library::LayoutGraph(Builder, Positioned)));
			// Layout never places Variable-class nodes; give any without a location one before taking the baseline.
			Library::PlaceUnpositionedNodes(Builder);
			const FMetaSoundFrontendDocumentBuilder& DocBuilder = Builder->GetConstBuilder();
			const TMap<FGuid, TMap<FGuid, FVector2D>> Before = ReadLocations(DocBuilder);

			// Nothing to place: nothing moves.
			ASSERT_THAT(IsFalse(Library::PlaceUnpositionedNodes(Builder)));

			const FMetasoundFrontendClassName FilterClass(TEXT("UE"), TEXT("Biquad Filter"), TEXT("Audio"));
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			const FMetaSoundNodeHandle Added = Builder->AddNodeByClassName(FilterClass, Result, Library::GetHighestClassVersion(FilterClass).Major);
			ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded));
			ASSERT_THAT(IsTrue(ReadLocations(DocBuilder).FindChecked(Added.NodeID).IsEmpty()));

			ASSERT_THAT(IsTrue(Library::PlaceUnpositionedNodes(Builder)));
			const TMap<FGuid, TMap<FGuid, FVector2D>> After = ReadLocations(DocBuilder);
			ASSERT_THAT(IsFalse(After.FindChecked(Added.NodeID).IsEmpty()));
			for (const TPair<FGuid, TMap<FGuid, FVector2D>>& Pair : Before)
			{
				ASSERT_THAT(IsTrue(Pair.Value.OrderIndependentCompareEqual(After.FindChecked(Pair.Key))));
			}
		}
	};
} // namespace UE::MetaSoundToolset::Layout::Test

#endif // WITH_DEV_AUTOMATION_TESTS
