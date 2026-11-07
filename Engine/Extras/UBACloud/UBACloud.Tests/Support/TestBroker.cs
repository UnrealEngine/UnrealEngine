// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Options;
using UBACloud.Commands;
using UBACloud.Leases;

namespace UBACloud.Tests.Support
{
	/// <summary>
	/// Broker settings for tests that build the lease services by hand.
	/// </summary>
	public static class TestBroker
	{
		/// <summary>
		/// Settings with <paramref name="coresPerHelper"/> and the given limits; anything but <c>fake</c> as cloud means real helper addresses.
		/// </summary>
		public static IOptions<BrokerOptions> Options(int coresPerHelper, CasPartition partition = CasPartition.Shared, int maxHelpers = 10, int maxLeasesPerHelper = 100,
			int maxLifetimeHours = 12, int warmMinutes = 10, bool forceSpotStockout = false, string cloud = "gcp")
			=> Microsoft.Extensions.Options.Options.Create(new BrokerOptions
			{
				Cloud = cloud,
				CasPartition = partition,
				ForceSpotStockout = forceSpotStockout,
				Limits = new BrokerLimits
				{
					CoresPerHelper = coresPerHelper,
					MaxHelpers = maxHelpers,
					MaxLeasesPerHelper = maxLeasesPerHelper,
					MaxLifetimeHours = maxLifetimeHours,
					WarmMinutes = warmMinutes,
				},
			});
	}
}
