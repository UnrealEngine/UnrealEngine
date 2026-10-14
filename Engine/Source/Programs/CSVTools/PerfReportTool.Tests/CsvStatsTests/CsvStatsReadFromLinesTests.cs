using CSVStats;
using Xunit;

namespace PerfReportTool.Tests.CsvStatsTests
{
	public class CsvStatsReadFromLinesTests
	{
		private const string EndHeaderMetadata = "[HasHeaderRowAtEnd],1,[platform],Test";

		[Fact]
		public void ReadCSVFromLines_EndHeaderMissingEventsColumn_ThrowsInvalidCsv()
		{
			// A dropped chunk fused the tail of the last data row onto the remainder of the end header
			string[] lines =
			{
				"EVENTS,FrameTime",
				",16.6,1.0",
				",16.7,1.1",
				",16.8,1.2,1.3,GameThreadTime,FrameTime,RenderThreadTime",
				EndHeaderMetadata,
			};

			Assert.Throws<InvalidCsvException>(() => CsvStats.ReadCSVFromLines(lines));
		}

		[Fact]
		public void ReadCSVFromLines_EndHeaderMissingEventsColumn_HeaderOnlyRead_ThrowsInvalidCsv()
		{
			string[] lines =
			{
				"EVENTS,FrameTime",
				",16.6,1.0",
				",16.8,1.2,1.3,GameThreadTime,FrameTime",
				EndHeaderMetadata,
			};

			Assert.Throws<InvalidCsvException>(() => CsvStats.ReadCSVFromLines(lines, skipReadingData: true));
		}

		[Fact]
		public void ReadCSVFromLines_EndHeaderWithStatsAddedMidCapture_Reads()
		{
			string[] lines =
			{
				"EVENTS,FrameTime",
				",16.6",
				",16.7,2.0",
				",16.8,2.1,3.0",
				"EVENTS,FrameTime,GameThreadTime,RenderThreadTime",
				EndHeaderMetadata,
			};

			CsvStats stats = CsvStats.ReadCSVFromLines(lines);

			Assert.Equal(new[] { 16.6f, 16.7f, 16.8f }, stats.Stats["frametime"].samples);
			Assert.Equal(3.0f, stats.Stats["renderthreadtime"].samples[2]);
		}

		[Fact]
		public void ReadCSVFromLines_EndHeaderWiderThanEveryRow_Reads()
		{
			// Size-capped captures stop writing rows but keep registering stats
			string[] lines =
			{
				"EVENTS,FrameTime",
				",16.6",
				",16.7",
				"EVENTS,FrameTime,GameThreadTime,RenderThreadTime",
				"[HasHeaderRowAtEnd],1,[CsvMaxFileBytesReached],1",
			};

			CsvStats stats = CsvStats.ReadCSVFromLines(lines);

			Assert.Equal(new[] { 16.6f, 16.7f }, stats.Stats["frametime"].samples);
		}
	}
}
