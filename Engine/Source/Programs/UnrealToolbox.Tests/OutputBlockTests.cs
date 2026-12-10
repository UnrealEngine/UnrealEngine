// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="OutputBlock.Deliver"/>'s routing directly, without a process: a
	/// <see cref="MergedOutputBlock"/> sends both streams to its one target (the <c>StdErr ?? StdOut</c>
	/// fallback), and a <see cref="SplitOutputBlock"/> sends each stream to its own target, tagged with its
	/// <see cref="OutputSource"/>.
	/// </summary>
	public class OutputBlockTests
	{
		[Fact]
		public void MergedBlock_stdOutLine_reachesTheMergedTarget()
		{
			List<string> merged = new List<string>();
			MergedOutputBlock block = new MergedOutputBlock(line => merged.Add(line));

			block.Deliver("out-line", OutputSource.StdOut);

			Assert.Equal(new[] { "out-line" }, merged);
		}

		[Fact]
		public void MergedBlock_stdErrLine_reachesTheSameMergedTarget()
		{
			List<string> merged = new List<string>();
			MergedOutputBlock block = new MergedOutputBlock(line => merged.Add(line));

			block.Deliver("out-line", OutputSource.StdOut);
			block.Deliver("err-line", OutputSource.StdErr);

			// No stderr target, so the stderr line falls back to the stdout one — both land in arrival order.
			Assert.Null(block.StdErr);
			Assert.Equal(new[] { "out-line", "err-line" }, merged);
		}

		[Fact]
		public void MergedBlock_nullTarget_throwsAtConstruction()
		{
			Assert.Throws<ArgumentNullException>(() => new MergedOutputBlock(null!));
		}

		[Fact]
		public void SplitBlock_stdOutLine_reachesOnlyTheStdOutTarget()
		{
			List<OutputLine> stdOut = new List<OutputLine>();
			List<OutputLine> stdErr = new List<OutputLine>();
			SplitOutputBlock block = new SplitOutputBlock(stdOut.Add, stdErr.Add);

			block.Deliver("out-line", OutputSource.StdOut);

			Assert.Equal(new[] { new OutputLine("out-line", OutputSource.StdOut) }, stdOut);
			Assert.Empty(stdErr);
		}

		[Fact]
		public void SplitBlock_stdErrLine_reachesOnlyTheStdErrTarget()
		{
			List<OutputLine> stdOut = new List<OutputLine>();
			List<OutputLine> stdErr = new List<OutputLine>();
			SplitOutputBlock block = new SplitOutputBlock(stdOut.Add, stdErr.Add);

			block.Deliver("err-line", OutputSource.StdErr);

			Assert.Equal(new[] { new OutputLine("err-line", OutputSource.StdErr) }, stdErr);
			Assert.Empty(stdOut);
		}

		[Fact]
		public void SplitBlock_nullTarget_throwsAtConstruction()
		{
			Assert.Throws<ArgumentNullException>(() => new SplitOutputBlock(null!, _ => { }));
			Assert.Throws<ArgumentNullException>(() => new SplitOutputBlock(_ => { }, null!));
		}
	}
}
