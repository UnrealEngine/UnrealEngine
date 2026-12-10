// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
using HordeServer.Aws;

namespace HordeServer.Tests.Compute
{
	[TestClass]
	public class ComputeServiceTests
	{
		[TestMethod]
		[DataRow("192.168.1.1")]
		[DataRow("::ffff:192.168.1.1")]
		public void TryGetNetworkConfigMatchesCidrBlock(string ip)
		{
			ComputeConfig config = new() { Networks = { new NetworkConfig { Id = "test", CidrBlock = "192.168.0.0/16" } } };
			Assert.IsTrue(config.TryGetNetworkConfig(IPAddress.Parse(ip), out _));
		}

		[TestMethod]
		public void CloudWatchDimensionsAreCreatedForNonEmptyValues()
		{
			List<Amazon.CloudWatch.Model.Dimension>? dimensions = AwsCloudWatchMetricExporter.TryCreateDimensions("cluster", "pool", "cores");
			Assert.IsNotNull(dimensions);
			CollectionAssert.AreEqual(new[] { "cluster", "pool", "cores" }, dimensions.Select(x => x.Value).ToArray());
		}

		[TestMethod]
		[DataRow("", "pool", "cores")]
		[DataRow("cluster", "", "cores")]
		[DataRow("cluster", " ", "cores")]
		[DataRow("cluster", "pool", "")]
		public void CloudWatchDimensionsAreSkippedForEmptyValues(string clusterId, string poolId, string resourceName)
		{
			Assert.IsNull(AwsCloudWatchMetricExporter.TryCreateDimensions(clusterId, poolId, resourceName));
		}
	}
}
