set( EXE_NAME EncApp )

set( SRC_FILES
  EncAppCfg.cpp
  YuvIO.cpp
  main.cpp
)

set( INC_FILES
  EncAppCfg.h
  YuvIO.h
)

add_executable( ${EXE_NAME} ${SRC_FILES} ${INC_FILES} )
target_link_libraries( ${EXE_NAME} EncoderLib )
set_target_properties( ${EXE_NAME} PROPERTIES FOLDER app )
