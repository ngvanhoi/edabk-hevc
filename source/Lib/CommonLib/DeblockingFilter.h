#pragma once

#include "Buffer.h"
#include "CommonDef.h"

class Picture;
class PictureCodingStructure;

Int deblockBeta(Int qp);

void filterDeblockSegment(PelBuf rec, ChromaFormat chromaFormat, Int bitDepth, Int chromaQpOffset,
                          Int betaOffsetDiv2, Int tcOffsetDiv2,
                          UInt lumaX, UInt lumaY, DeblockEdgeDir direction,
                          ComponentID component, UInt strength, Int qpP, Int qpQ, UInt length,
                          bool disableP = false, bool disableQ = false);

void deblockIntraPicture(Picture& pic);
