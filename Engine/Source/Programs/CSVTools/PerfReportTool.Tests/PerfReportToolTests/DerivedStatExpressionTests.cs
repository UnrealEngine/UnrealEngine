// Copyright Epic Games, Inc. All Rights Reserved.

using CSVStats;
using PerfReportTool.Tests.TestHelpers;
using Xunit;

namespace PerfReportTool.Tests.PerfReportToolTests
{
	public class DerivedStatExpressionTests
	{
		private static void AddStat(CsvStats csvStats, string name, params float[] samples)
		{
			csvStats.AddStat(CsvTestHelper.CreateStatSamples(name, samples));
		}

		[Fact]
		public void MakeDerivedStatFromExpression_QuotedStatNameWithParens_Resolves()
		{
			// Parens in a stat name used to reach DataColumn.Expression unescaped, where they parsed as a
			// function call and the whole expression silently evaluated to null.
			var csvStats = new CsvStats();
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f, 3.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"Derived='Audio/AudioMixerRenderThread(GT)/RenderAudio'*2");

			Assert.NotNull(derived);
			Assert.Equal(2.0, (double)derived.samples[0], 3);
			Assert.Equal(4.0, (double)derived.samples[1], 3);
			Assert.Equal(6.0, (double)derived.samples[2], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_AddStatsWildcardOverParenthesizedNames_SumsMatches()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f);
			AddStat(csvStats, "Audio/AudioMixerRenderThread(AT)/RenderAudio", 10.0f, 20.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"RenderAudioAllThreads=addstats('Audio/AudioMixerRenderThread(*)/RenderAudio')");

			Assert.NotNull(derived);
			Assert.Equal(11.0, (double)derived.samples[0], 3);
			Assert.Equal(22.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_StatNamesWithSlashes_StillResolve()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "LLM/Audio", 10.0f, 20.0f);
			AddStat(csvStats, "LLM/Audio/AudioStreamCacheCompressedData", 1.0f, 2.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"LLMDerived/AudioCore='LLM/Audio'-'LLM/Audio/AudioStreamCacheCompressedData'");

			Assert.NotNull(derived);
			Assert.Equal(9.0, (double)derived.samples[0], 3);
			Assert.Equal(18.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_SameStatReferencedTwice_Resolves()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"Derived='Audio/AudioMixerRenderThread(GT)/RenderAudio'+'Audio/AudioMixerRenderThread(GT)/RenderAudio'");

			Assert.NotNull(derived);
			Assert.Equal(2.0, (double)derived.samples[0], 3);
			Assert.Equal(4.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_SameStatReferencedInDifferentCase_SharesOneColumn()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"Derived='Audio/AudioMixerRenderThread(GT)/RenderAudio'+'AUDIO/audiomixerrenderthread(gt)/RENDERAUDIO'");

			Assert.NotNull(derived);
			Assert.Equal(2.0, (double)derived.samples[0], 3);
			Assert.Equal(4.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_AddStatsUnquotedWildcardWithParens_SumsMatches()
		{
			// Unquoted args let ReadBracketString count the stat name's own parens, so this form only works
			// while they stay balanced.
			var csvStats = new CsvStats();
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f);
			AddStat(csvStats, "Audio/AudioMixerRenderThread(AT)/RenderAudio", 10.0f, 20.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"RenderAudio_AllThreads=addstats(Audio/AudioMixerRenderThread(*)/RenderAudio)");

			Assert.NotNull(derived);
			Assert.Equal(11.0, (double)derived.samples[0], 3);
			Assert.Equal(22.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_BuiltinFunctionNameAlsoExistsAsStat_ResolvesAsFunction()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "cumulative", 100.0f, 100.0f, 100.0f);
			AddStat(csvStats, "Audio/AudioMixerRenderThread(GT)/RenderAudio", 1.0f, 2.0f, 3.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression(
				"Derived=cumulative('Audio/AudioMixerRenderThread(GT)/RenderAudio')");

			Assert.NotNull(derived);
			Assert.Equal(1.0, (double)derived.samples[0], 3);
			Assert.Equal(3.0, (double)derived.samples[1], 3);
			Assert.Equal(6.0, (double)derived.samples[2], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_NonStatTokensPassThrough()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "frametime", 16.0f, 16.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression("Derived=(frametime+4)/2");

			Assert.NotNull(derived);
			Assert.Equal(10.0, (double)derived.samples[0], 3);
			Assert.Equal(10.0, (double)derived.samples[1], 3);
		}

		[Fact]
		public void MakeDerivedStatFromExpression_MissingStat_ReturnsNull()
		{
			var csvStats = new CsvStats();
			AddStat(csvStats, "frametime", 16.0f, 16.0f);

			StatSamples derived = csvStats.MakeDerivedStatFromExpression("Derived='Audio/NotPresent(GT)/RenderAudio'*2");

			Assert.Null(derived);
		}
	}
}
