// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagsTestUtil.h"

#include "VerseTagsTestSuite.verse_tags_test_tag_animal.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect_butterfly.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect_wasp.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal_horse.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal_human.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_bike.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_bike_ducati.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_car.gen.ipp"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_car_saab.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagsTestUtil)

namespace verse
{
	VERSE_TAGS_TEST_TAG_ANIMAL_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_BUTTERFLY_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_WASP_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_HORSE_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_HUMAN_IMPL()
	VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_IMPL()
	VERSE_TAGS_TEST_TAG_VEHICLE_BIKE_DUCATI_IMPL()
	VERSE_TAGS_TEST_TAG_VEHICLE_BIKE_IMPL()
	VERSE_TAGS_TEST_TAG_VEHICLE_CAR_IMPL()
	VERSE_TAGS_TEST_TAG_VEHICLE_CAR_SAAB_IMPL()
	VERSE_TAGS_TEST_TAG_VEHICLE_IMPL()
}