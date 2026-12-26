set( EXE_NAME ModelTests )

find_package( Threads REQUIRED )

add_executable( ${EXE_NAME}
  ModelTestsMain.cpp
  TestCommon.h
  TestCoreAndExact.cpp
  TestFastPipeline.cpp
  TestOptimizationAndSafety.cpp
  ../EncApp/EncAppCfg.cpp
)
target_link_libraries( ${EXE_NAME} EncoderLib Threads::Threads )
set_target_properties( ${EXE_NAME} PROPERTIES FOLDER app )
