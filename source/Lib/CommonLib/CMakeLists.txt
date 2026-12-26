set( LIB_NAME CommonLib )

set( SRC_FILES
  BitStream.cpp
  ContextModelling.cpp
  Contexts.cpp
  DeblockingFilter.cpp
  DeblockingPicture.cpp
  IntraPrediction.cpp
  Picture.cpp
  PictureCodingStructure.cpp
  Quant.cpp
  QuantRDOQ.cpp
  RdCost.cpp
  Rom.cpp
  SampleAdaptiveOffset.cpp
  Transform.cpp
  TrQuant.cpp
  FixedPointQuant.cpp
  UnitTools.cpp
)

set( INC_FILES
  Area.h
  BenchCounters.h
  BitStream.h
  Buffer.h
  ChromaFormat.h
  CommonDef.h
  ContextModelling.h
  Contexts.h
  ContextTables.h
  DeblockingFilter.h
  IntraPrediction.h
  ParameterSets.h
  Picture.h
  PictureCodingStructure.h
  Quant.h
  QuantRDOQ.h
  RdCost.h
  Rom.h
  SampleAdaptiveOffset.h
  Slice.h
  Transform.h
  TrQuant.h
  FixedPointQuant.h
  TypeDef.h
  Unit.h
  UnitTools.h
)

add_library( ${LIB_NAME} STATIC ${SRC_FILES} ${INC_FILES} )

target_include_directories( ${LIB_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_SOURCE_DIR}/source/Lib
)

set_target_properties( ${LIB_NAME} PROPERTIES FOLDER lib )
