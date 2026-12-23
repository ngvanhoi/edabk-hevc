set( LIB_NAME EncoderLib )

set( SRC_FILES
  BinEncoder.cpp
  CABACWriter.cpp
  CtuStreamPipeline.cpp
  EncCu.cpp
  EncGOP.cpp
  EncLib.cpp
  EncSampleAdaptiveOffset.cpp
  EncSlice.cpp
  IntraSearch.cpp
  NALWriter.cpp
  FlatEncCu.cpp
  IntraPreAnalysis.cpp
  IntraRdoSearch.cpp
  StaticRateEstimator.cpp
  VLCWriter.cpp
)

set( INC_FILES
  BinEncoder.h
  CABACWriter.h
  CtuStreamPipeline.h
  EncCu.h
  EncGOP.h
  EncLib.h
  EncSampleAdaptiveOffset.h
  EncSlice.h
  IntraSearch.h
  NALWriter.h
  FlatEncCu.h
  IntraPreAnalysis.h
  IntraRdoSearch.h
  StaticRateEstimator.h
  VLCWriter.h
)

add_library( ${LIB_NAME} STATIC ${SRC_FILES} ${INC_FILES} )

target_include_directories( ${LIB_NAME} PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_SOURCE_DIR}/source/Lib
)

target_link_libraries( ${LIB_NAME} PUBLIC CommonLib )
set_target_properties( ${LIB_NAME} PROPERTIES FOLDER lib )
