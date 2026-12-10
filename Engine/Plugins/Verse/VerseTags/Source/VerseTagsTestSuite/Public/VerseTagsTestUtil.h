// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tag.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagInstanceContainer.h"

#include "VerseTagsTestSuite.verse_tags_test_tag_animal.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect_butterfly.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_insect_wasp.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal_horse.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_animal_mammal_human.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_bike.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_bike_ducati.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_car.gen.h"
#include "VerseTagsTestSuite.verse_tags_test_tag_vehicle_car_saab.gen.h"

#include "VerseTagsTestUtil.generated.h"

namespace verse 
{

class verse_tags_test_tag_animal : public tag { VERSE_TAGS_TEST_TAG_ANIMAL_DEF() };
class verse_tags_test_tag_animal_insect : public verse_tags_test_tag_animal { VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_DEF() };
class verse_tags_test_tag_animal_insect_butterfly : public verse_tags_test_tag_animal_insect { VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_BUTTERFLY_DEF() };
class verse_tags_test_tag_animal_insect_wasp : public verse_tags_test_tag_animal_insect { VERSE_TAGS_TEST_TAG_ANIMAL_INSECT_WASP_DEF() };
class verse_tags_test_tag_animal_mammal : public verse_tags_test_tag_animal { VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_DEF() };
class verse_tags_test_tag_animal_mammal_horse : public verse_tags_test_tag_animal_mammal { VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_HORSE_DEF() };
class verse_tags_test_tag_animal_mammal_human : public verse_tags_test_tag_animal_mammal { VERSE_TAGS_TEST_TAG_ANIMAL_MAMMAL_HUMAN_DEF() };
class verse_tags_test_tag_vehicle : public tag { VERSE_TAGS_TEST_TAG_VEHICLE_DEF() };
class verse_tags_test_tag_vehicle_bike : public verse_tags_test_tag_vehicle { VERSE_TAGS_TEST_TAG_VEHICLE_BIKE_DEF() };
class verse_tags_test_tag_vehicle_bike_ducati : public verse_tags_test_tag_vehicle_bike { VERSE_TAGS_TEST_TAG_VEHICLE_BIKE_DUCATI_DEF() };
class verse_tags_test_tag_vehicle_car : public verse_tags_test_tag_vehicle { VERSE_TAGS_TEST_TAG_VEHICLE_CAR_DEF() };
class verse_tags_test_tag_vehicle_car_saab : public verse_tags_test_tag_vehicle_car { VERSE_TAGS_TEST_TAG_VEHICLE_CAR_SAAB_DEF() };

} // namespace verse 

UCLASS(MinimalAPI)
class UVerseTagsTestObject1 : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = Tags)
	FVerseTagTypeInfoContainer TagContainer;
};

UCLASS(MinimalAPI)
class UVerseTagsTestObject2 : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = Tags)
	FVerseTagInstanceContainer TagContainer;
};

#define DECLARE_VERSE_TAGS_TEST_VARIABLES() \
	FVerseTagTypeInfo InvalidTagTypeInfo; \
	FVerseTagTypeInfo OtherInvalidTagTypeInfo; \
	verse::tag* TagDucati = nullptr; \
	verse::tag* TagSaab = nullptr; \
	verse::tag* TagHuman = nullptr; \
	verse::tag* TagButterfly = nullptr; \
	verse::tag* TagWasp = nullptr;

#define INITIALIZE_VERSE_TAGS_TEST_VARIABLES() \
	TagDucati = NewObject<verse::verse_tags_test_tag_vehicle_bike_ducati>(); \
	TagSaab = NewObject<verse::verse_tags_test_tag_vehicle_car_saab>(); \
	TagHuman = NewObject<verse::verse_tags_test_tag_animal_mammal_human>(); \
	TagButterfly = NewObject<verse::verse_tags_test_tag_animal_insect_butterfly>(); \
	TagWasp = NewObject<verse::verse_tags_test_tag_animal_insect_wasp>();

#define UNINITIALIZE_VERSE_TAGS_TEST_VARIABLES() \
	TagDucati = nullptr; \
	TagSaab = nullptr; \
	TagHuman = nullptr; \
	TagButterfly = nullptr; \
	TagWasp = nullptr;

