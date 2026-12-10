// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "DNA3Asset.h"
#include "DNA3CoordinateSystem.h"

#include <dna3/DNA.h>
#include <dna3/Fragment.h>
#include <dna3/views/Descriptor.h>
#include <dna3algo/CoordinateSystem.h>
#include <tdm/CoordSys.h>
#include <tdm/Types.h>

namespace UE::DNA3Editor::Private
{
	// A coordinate system as dna3algo::convertCoordinateSystem takes one.
	struct FCoordinateConvention
	{
		tdm::coord_sys Axes;
		tdm::rot_sign Signs;
		dna3::FaceWinding Winding;
	};

	// EDNA3AxisDirection's values are tdm::axis_dir's.
	static_assert(static_cast<int32>(EDNA3AxisDirection::Left) == static_cast<int32>(tdm::axis_dir::left));
	static_assert(static_cast<int32>(EDNA3AxisDirection::Right) == static_cast<int32>(tdm::axis_dir::right));
	static_assert(static_cast<int32>(EDNA3AxisDirection::Up) == static_cast<int32>(tdm::axis_dir::up));
	static_assert(static_cast<int32>(EDNA3AxisDirection::Down) == static_cast<int32>(tdm::axis_dir::down));
	static_assert(static_cast<int32>(EDNA3AxisDirection::Front) == static_cast<int32>(tdm::axis_dir::front));
	static_assert(static_cast<int32>(EDNA3AxisDirection::Back) == static_cast<int32>(tdm::axis_dir::back));

	inline FCoordinateConvention ConventionOf(const FDNA3CoordinateSystem& System)
	{
		const auto Axis = [](EDNA3AxisDirection Direction) { return static_cast<tdm::axis_dir>(Direction); };
		const auto Sign = [](EDNA3RotationDirection Direction) { return Direction == EDNA3RotationDirection::Negative ? tdm::rot_dir::negative : tdm::rot_dir::positive; };
		return {
			{Axis(System.XAxis), Axis(System.YAxis), Axis(System.ZAxis)},
			{Sign(System.XRotation), Sign(System.YRotation), Sign(System.ZRotation)},
			System.FaceWinding == EDNA3FaceWinding::Clockwise ? dna3::FaceWinding::CW : dna3::FaceWinding::CCW};
	}

	// The system Fragment declares, as the options name one.
	inline FDNA3CoordinateSystem SystemOf(const dna3::Fragment& Fragment)
	{
		const dna3::Descriptor<dna3::ReadOnly> Descriptor = Fragment.descriptor();
		const tdm::coord_sys Axes = Descriptor.coordinateSystem();
		const tdm::rot_sign Signs = Descriptor.rotationSigns();
		const auto Axis = [](tdm::axis_dir Direction) { return static_cast<EDNA3AxisDirection>(Direction); };
		const auto Sign = [](tdm::rot_dir Direction) { return Direction == tdm::rot_dir::negative ? EDNA3RotationDirection::Negative : EDNA3RotationDirection::Positive; };
		FDNA3CoordinateSystem System;
		System.XAxis = Axis(Axes.x);
		System.YAxis = Axis(Axes.y);
		System.ZAxis = Axis(Axes.z);
		System.XRotation = Sign(Signs.x);
		System.YRotation = Sign(Signs.y);
		System.ZRotation = Sign(Signs.z);
		System.FaceWinding = Descriptor.faceWindingOrder() == dna3::FaceWinding::CW ? EDNA3FaceWinding::Clockwise : EDNA3FaceWinding::CounterClockwise;
		return System;
	}

	inline TConstArrayView<const dna3::Fragment*> FragmentsOf(const dna3::DNA& DNA)
	{
		const av::ArrayView<const dna3::Fragment* const> Fragments = DNA.fragments();
		return MakeArrayView(Fragments.data(), static_cast<int32>(Fragments.size()));
	}

	// Whether every fragment declares Convention, so that storing them under it converts nothing.
	inline bool AreStoredIn(TConstArrayView<const dna3::Fragment*> Fragments, const FCoordinateConvention& Convention)
	{
		for (const dna3::Fragment* Fragment : Fragments)
		{
			const dna3::Descriptor<dna3::ReadOnly> Descriptor = Fragment->descriptor();
			if (!(Descriptor.coordinateSystem() == Convention.Axes) || !(Descriptor.rotationSigns() == Convention.Signs) || Descriptor.faceWindingOrder() != Convention.Winding)
			{
				return false;
			}
		}
		return true;
	}

	// The rotation sequence the fragments of one stored image declare under Convention, the one
	// their conversion to it takes: the first fragment's through the library's detector. Fragments
	// holds at least one.
	inline tdm::rot_seq SequenceUnder(TConstArrayView<const dna3::Fragment*> Fragments, const FCoordinateConvention& Convention)
	{
		const dna3::Descriptor<dna3::ReadOnly> Descriptor = Fragments[0]->descriptor();
		return dna3algo::detectRotationSequence(Descriptor.coordinateSystem(), Descriptor.rotationSequence(), Convention.Axes);
	}
}
