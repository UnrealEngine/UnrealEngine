// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using PerfReportTool;
using Xunit;

namespace PerfReportTool.Tests.PerfReportToolTests
{
	// Covers the XmlVariableDumpBuilder.Create factory validation. Add/Dump need a CachedCsvFile and
	// ReportXML, so they're exercised by the VariableDumpTests integration tests instead.
	public class XmlVariableDumpBuilderTests
	{
		[Fact]
		public void Create_NoOutputs_ReturnsNull()
		{
			var builder = XmlVariableDumpBuilder.Create(
				XmlVariableDumpBuilder.OutputTypes.None, dumpAllVariables: true, variablesJsonOutPath: "vars.json", indentJson: true);
			Assert.Null(builder);
		}

		[Fact]
		public void Create_JsonOutputWithoutPath_Throws()
		{
			Assert.Throws<ArgumentException>(() => XmlVariableDumpBuilder.Create(
				XmlVariableDumpBuilder.OutputTypes.Json, dumpAllVariables: false, variablesJsonOutPath: null, indentJson: true));
		}

		[Fact]
		public void Create_JsonOutputWithPath_ReturnsInstance()
		{
			var builder = XmlVariableDumpBuilder.Create(
				XmlVariableDumpBuilder.OutputTypes.Json, dumpAllVariables: false, variablesJsonOutPath: "vars.json", indentJson: true);
			Assert.NotNull(builder);
		}

		[Fact]
		public void Create_LogOutput_DoesNotRequirePath()
		{
			var builder = XmlVariableDumpBuilder.Create(
				XmlVariableDumpBuilder.OutputTypes.Log, dumpAllVariables: false, variablesJsonOutPath: null, indentJson: false);
			Assert.NotNull(builder);
		}
	}
}
