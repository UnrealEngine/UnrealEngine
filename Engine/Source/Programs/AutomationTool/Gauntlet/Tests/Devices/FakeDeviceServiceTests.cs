// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool.DeviceReservation;
using Gauntlet.SelfTest;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using System.Net;
using System.Net.Sockets;

namespace Gauntlet.Tests.Devices
{
	[TestClass]
	[DoNotParallelize]
	public sealed class FakeDeviceServiceTests
	{
		static Reservation Create(FakeDeviceService Service, string DeviceType, string DeviceName = "", Reservation.Tags? Tags = null)
		{
			return Reservation.Create(Service.BaseUri, new[] { DeviceType }, TimeSpan.FromMinutes(5), 0, "POOL", DeviceName, Tags);
		}

		[TestMethod]
		public void Create_NamedDevice_ReservesThatName()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Reservation Result = Create(Service, "Win64:Unspecified", "Win64-TestDevice-Name");

			Assert.AreEqual(1, Result.DeviceNames.Length);
			Assert.AreEqual("Win64-TestDevice-Name", Result.DeviceNames[0]);
			Assert.AreNotEqual(Guid.Empty, Result.Guid);

			Device Found = Device.Get(Service.BaseUri, "Win64-TestDevice-Name");
			Assert.AreEqual("Win64-TestDevice-Name", Found.Name);
			Assert.AreEqual("Win64", Found.Type);
			Assert.AreEqual("127.0.0.1", Found.IPOrHostName);
		}

		[TestMethod]
		public void Create_RequiredTag_DeviceCarriesTag()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Reservation.Tags Wanted = new Reservation.Tags();
			Wanted.AddTag("Required Tag", Reservation.Tags.Type.Required);

			Reservation Result = Create(Service, "Win64:Unspecified", "", Wanted);

			CollectionAssert.AreEqual(new[] { "Required Tag" }, Device.Get(Service.BaseUri, Result.DeviceNames[0]).Tags);
		}

		[TestMethod]
		public void Create_PlatformOnly_DeviceTypeIsPlatform()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Reservation Result = Create(Service, "Linux:Unspecified");

			Device Found = Device.Get(Service.BaseUri, Result.DeviceNames[0]);
			Assert.AreEqual("Linux", Found.Type);
			Assert.AreEqual(0, Found.Tags.Count);
		}

		[TestMethod]
		public void Renew_KnownReservation_Succeeds()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Create(Service, "Win64:Unspecified").Renew(Service.BaseUri, TimeSpan.FromMinutes(10));
		}

		[TestMethod]
		public void ReportDeviceError_RecordsRequest()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Reservation Result = Create(Service, "Win64:Unspecified");
			string Name = Result.DeviceNames[0];

			Reservation.ReportDeviceError(Service.BaseUri.ToString(), Name, "x");

			CollectionAssert.Contains(Service.Requests.ToList(), "PUT /api/v1/deviceerror/" + Name);
		}

		[TestMethod]
		public void Delete_RemovesReservation()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Reservation Result = Create(Service, "Win64:Unspecified");

			Result.Delete(Service.BaseUri);

			CollectionAssert.Contains(Service.Requests.ToList(), "DELETE /api/v1/reservations/" + Result.Guid);
			Assert.Throws<WebException>(() => Result.Renew(Service.BaseUri, TimeSpan.FromMinutes(10)));
		}

		[TestMethod]
		public void Create_NoDeviceTypes_Returns400()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			using HttpClient Client = new HttpClient();
			using StringContent Body = new StringContent("{\"DeviceTypes\":[]}", System.Text.Encoding.UTF8, "application/json");

			using HttpResponseMessage Response = Client.PostAsync(new Uri(Service.BaseUri, "api/v1/reservations"), Body).GetAwaiter().GetResult();

			Assert.AreEqual(HttpStatusCode.BadRequest, Response.StatusCode);
		}

		[TestMethod]
		public void Create_LowerCasePropertyNames_Reserves()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			using HttpClient Client = new HttpClient();
			using StringContent Body = new StringContent("{\"devicetypes\":[\"Win64:Unspecified\"]}", System.Text.Encoding.UTF8, "application/json");

			using HttpResponseMessage Response = Client.PostAsync(new Uri(Service.BaseUri, "api/v1/reservations"), Body).GetAwaiter().GetResult();

			Assert.AreEqual(HttpStatusCode.OK, Response.StatusCode);
		}

		[TestMethod]
		public void Create_EmptyBody_Returns400()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			using HttpClient Client = new HttpClient();
			using StringContent Body = new StringContent("", System.Text.Encoding.UTF8, "application/json");

			using HttpResponseMessage Response = Client.PostAsync(new Uri(Service.BaseUri, "api/v1/reservations"), Body).GetAwaiter().GetResult();

			Assert.AreEqual(HttpStatusCode.BadRequest, Response.StatusCode);
		}

		[TestMethod]
		[DataRow("[]")]
		[DataRow("null")]
		public void Create_NonObjectRoot_Returns400(string Json)
		{
			using FakeDeviceService Service = new FakeDeviceService();
			using HttpClient Client = new HttpClient();
			using StringContent Body = new StringContent(Json, System.Text.Encoding.UTF8, "application/json");

			using HttpResponseMessage Response = Client.PostAsync(new Uri(Service.BaseUri, "api/v1/reservations"), Body).GetAwaiter().GetResult();

			Assert.AreEqual(HttpStatusCode.BadRequest, Response.StatusCode);
		}

		[TestMethod]
		public void Dispose_Twice_DoesNotThrow()
		{
			FakeDeviceService Service = new FakeDeviceService();
			Service.Dispose();
			Service.Dispose();
		}

		[TestMethod]
		public void UnknownRoute_Returns404()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			WebException Ex = Assert.Throws<WebException>(() => Device.Get(Service.BaseUri, "nope"));
			Assert.AreEqual(HttpStatusCode.NotFound, ((HttpWebResponse)Ex.Response!).StatusCode);
		}

		[TestMethod]
		public void BaseUri_IsLoopbackWithAssignedPort()
		{
			using FakeDeviceService Service = new FakeDeviceService();
			Assert.AreEqual("127.0.0.1", Service.BaseUri.Host);
			Assert.IsTrue(Service.BaseUri.Port > 0);
		}

		[TestMethod]
		public void Dispose_ReleasesPort()
		{
			FakeDeviceService Service = new FakeDeviceService();
			int Port = Service.BaseUri.Port;
			Service.Dispose();

			TcpListener Listener = new TcpListener(IPAddress.Loopback, Port);
			try
			{
				Listener.Start();
			}
			finally
			{
				Listener.Stop();
			}
		}
	}
}
