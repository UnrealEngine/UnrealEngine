// Copyright Epic Games, Inc. All Rights Reserved.

using System.Xml.Linq;
using CSVStats;
using PerfReportTool.Tests.TestHelpers;
using PerfSummaries;
using Xunit;

namespace PerfReportTool.Tests.PerfReportToolTests
{
	public class BoundedStatValuesSummaryTests
	{
		private static BoundedStatValuesSummary CreateRollingWindowMaxRatioSummary(int windowSizeFrames = 30, double multiplier = 100.0, string summaryStatName = "RenderAudioPercent30FrameMax")
		{
			string xml = $@"<summary type='boundedstatvalues'>
				<column name='{summaryStatName}' formula='rollingwindowmaxratio' stat='renderaudio' otherStat='frametime'
					windowSizeFrames='{windowSizeFrames}' multiplier='{multiplier}' summaryStatName='{summaryStatName}'/>
			</summary>";
			var element = XElement.Parse(xml);
			var vars = new XmlVariableMappings();
			return new BoundedStatValuesSummary(element, vars, "");
		}

		private static CsvStats CreateCsvStats(float[] renderAudio, float[] frameTime)
		{
			var csvStats = new CsvStats();
			csvStats.AddStat(CsvTestHelper.CreateStatSamples("renderaudio", renderAudio));
			csvStats.AddStat(CsvTestHelper.CreateStatSamples("frametime", frameTime));
			return csvStats;
		}

		[Theory]
		[InlineData(0)]
		[InlineData(-1)]
		public void Constructor_RollingWindowMaxRatioWithNonPositiveWindowSizeFrames_ThrowsInsteadOfCorrupting(int windowSizeFrames)
		{
			Assert.Throws<System.Exception>(() => CreateRollingWindowMaxRatioSummary(windowSizeFrames: windowSizeFrames));
		}

		[Fact]
		public void Constructor_RollingWindowMaxRatioWithoutOtherStat_ThrowsInsteadOfCorrupting()
		{
			string xml = @"<summary type='boundedstatvalues'>
				<column name='RenderAudioPercent30FrameMax' formula='rollingwindowmaxratio' stat='renderaudio' windowSizeFrames='30'/>
			</summary>";
			var element = XElement.Parse(xml);
			var vars = new XmlVariableMappings();
			Assert.Throws<System.Exception>(() => new BoundedStatValuesSummary(element, vars, ""));
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_ConstantRatio_MatchesInstantRatio()
		{
			var summary = CreateRollingWindowMaxRatioSummary();
			float[] renderAudio = new float[100];
			float[] frameTime = new float[100];
			for (int i = 0; i < 100; i++)
			{
				renderAudio[i] = 2.0f;
				frameTime[i] = 16.0f;
			}
			var csvStats = CreateCsvStats(renderAudio, frameTime);
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			Assert.True(rowData.Contains("renderaudiopercent30framemax"));
			double value = rowData.Get("renderaudiopercent30framemax").numericValue;
			Assert.Equal(100.0 * 2.0 / 16.0, value, 3);
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_SpikeInsideWindow_IsSmoothedNotRawPeak()
		{
			var summary = CreateRollingWindowMaxRatioSummary();
			float[] renderAudio = new float[100];
			float[] frameTime = new float[100];
			for (int i = 0; i < 100; i++)
			{
				renderAudio[i] = 1.0f;
				frameTime[i] = 16.0f;
			}
			// One single-frame spike.
			renderAudio[50] = 16.0f;

			var csvStats = CreateCsvStats(renderAudio, frameTime);
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			double value = rowData.Get("renderaudiopercent30framemax").numericValue;
			double rawSingleFramePeakPercent = 100.0 * 16.0 / 16.0;
			double baselinePercent = 100.0 * 1.0 / 16.0;
			// The 30-frame window smooths the single spike frame in with 29 baseline frames,
			// so the result should sit strictly between the baseline and the raw single-frame peak.
			Assert.True(value > baselinePercent);
			Assert.True(value < rawSingleFramePeakPercent);
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_OldSamplesAreEvicted_LateSpikeReachesFullRatio()
		{
			var summary = CreateRollingWindowMaxRatioSummary(windowSizeFrames: 5);
			// A long, zero-cost baseline followed by a spike lasting exactly one window. This is
			// deliberately the reverse ordering of "spike then baseline": if numSum/denSum were never
			// decremented for the sample leaving the window (i.e. a plain cumulative sum instead of a
			// sliding one), the huge denominator accumulated over the baseline would dilute the spike
			// down to a small fraction of a percent instead of the true 100%. Only a correctly-evicting
			// window - unaffected by that ancient history - reaches 100% once it contains just the 5
			// spike frames.
			int baselineFrameCount = 995;
			int spikeFrameCount = 5;
			float[] renderAudio = new float[baselineFrameCount + spikeFrameCount];
			float[] frameTime = new float[baselineFrameCount + spikeFrameCount];
			for (int i = 0; i < frameTime.Length; i++)
			{
				frameTime[i] = 16.0f;
			}
			for (int i = baselineFrameCount; i < renderAudio.Length; i++)
			{
				renderAudio[i] = 16.0f;
			}
			var csvStats = CreateCsvStats(renderAudio, frameTime);
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			double maxValue = rowData.Get("renderaudiopercent30framemax").numericValue;
			Assert.Equal(100.0, maxValue, 1);
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_FewerFramesThanWindow_DoesNotThrowAndReportsDefaultZero()
		{
			var summary = CreateRollingWindowMaxRatioSummary(windowSizeFrames: 30);
			float[] renderAudio = new float[] { 2.0f, 2.0f, 2.0f };
			float[] frameTime = new float[] { 16.0f, 16.0f, 16.0f };
			var csvStats = CreateCsvStats(renderAudio, frameTime);
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			double value = rowData.Get("renderaudiopercent30framemax").numericValue;
			// The window never fully populates (only 3 of 30 frames available), so the ratio is
			// never considered and the default-initialized maxRatio of 0.0 is reported.
			Assert.Equal(0.0, value);
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_ZeroFrameTime_DoesNotThrowOrProduceInfinity()
		{
			var summary = CreateRollingWindowMaxRatioSummary(windowSizeFrames: 5);
			float[] renderAudio = new float[10];
			float[] frameTime = new float[10];
			var csvStats = CreateCsvStats(renderAudio, frameTime);
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			double value = rowData.Get("renderaudiopercent30framemax").numericValue;
			Assert.Equal(0.0, value);
		}

		[Fact]
		public void WriteSummaryData_RollingWindowMaxRatio_MissingStat_DoesNotThrow()
		{
			var summary = CreateRollingWindowMaxRatioSummary();
			var csvStats = new CsvStats();
			csvStats.AddStat(CsvTestHelper.CreateStatSamples("frametime", new float[] { 16.0f }));
			var rowData = new SummaryTableRowData();

			summary.WriteSummaryData(false, csvStats, csvStats, false, rowData, null);

			Assert.False(rowData.Contains("renderaudiopercent30framemax"));
		}
	}
}
