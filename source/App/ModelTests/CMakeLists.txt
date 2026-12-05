set( EXE_NAME ModelTests )

add_executable( ${EXE_NAME}
  ModelTests.cpp
  ../EncApp/EncAppCfg.cpp
)
target_link_libraries( ${EXE_NAME} EncoderLib )
set_target_properties( ${EXE_NAME} PROPERTIES FOLDER app )
