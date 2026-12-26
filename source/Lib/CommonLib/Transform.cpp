#include "Transform.h"
#include "Rom.h"

#include <cassert>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace
{
void partialButterfly4(const TCoeff* src, TCoeff* dst, Int shift, Int line)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;

  for (Int j = 0; j < line; ++j)
  {
    const TCoeff e0 = src[0] + src[3];
    const TCoeff o0 = src[0] - src[3];
    const TCoeff e1 = src[1] + src[2];
    const TCoeff o1 = src[1] - src[2];

    dst[0]        = (g_aiT4[TRANSFORM_FORWARD][0][0] * e0 + g_aiT4[TRANSFORM_FORWARD][0][1] * e1 + add) >> shift;
    dst[2 * line] = (g_aiT4[TRANSFORM_FORWARD][2][0] * e0 + g_aiT4[TRANSFORM_FORWARD][2][1] * e1 + add) >> shift;
    dst[line]     = (g_aiT4[TRANSFORM_FORWARD][1][0] * o0 + g_aiT4[TRANSFORM_FORWARD][1][1] * o1 + add) >> shift;
    dst[3 * line] = (g_aiT4[TRANSFORM_FORWARD][3][0] * o0 + g_aiT4[TRANSFORM_FORWARD][3][1] * o1 + add) >> shift;

    src += 4;
    dst++;
  }
}

void fastForwardDst(const TCoeff* block, TCoeff* coeff, Int shift)
{
  const TCoeff rndFactor = (shift > 0) ? (1 << (shift - 1)) : 0;
  for (Int i = 0; i < 4; ++i)
  {
    const TCoeff c[4] = {block[4 * i + 0], block[4 * i + 1], block[4 * i + 2], block[4 * i + 3]};
    for (Int row = 0; row < 4; ++row)
    {
      TCoeff result = 0;
      for (Int col = 0; col < 4; ++col)
      {
        result += c[col] * g_as_DST_MAT_4[TRANSFORM_FORWARD][row][col];
      }
      coeff[(row * 4) + i] = rightShift((result + rndFactor), shift);
    }
  }
}

void fastInverseDst(const TCoeff* tmp, TCoeff* block, Int shift,
                    TCoeff outputMinimum, TCoeff outputMaximum)
{
  const TCoeff rndFactor = (shift > 0) ? (1 << (shift - 1)) : 0;
  for (Int i = 0; i < 4; ++i)
  {
    const TCoeff c[4] = {tmp[i], tmp[4 + i], tmp[8 + i], tmp[12 + i]};
    for (Int col = 0; col < 4; ++col)
    {
      TCoeff& result = block[(i * 4) + col];
      result = 0;
      for (Int row = 0; row < 4; ++row)
      {
        result += c[row] * g_as_DST_MAT_4[TRANSFORM_INVERSE][row][col];
      }
      result = Clip3(outputMinimum, outputMaximum, rightShift((result + rndFactor), shift));
    }
  }
}

void partialButterflyInverse4(const TCoeff* src, TCoeff* dst, Int shift, Int line,
                              TCoeff outputMinimum, TCoeff outputMaximum)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;

  for (Int j = 0; j < line; ++j)
  {
    const TCoeff o0 = g_aiT4[TRANSFORM_INVERSE][1][0] * src[line] + g_aiT4[TRANSFORM_INVERSE][3][0] * src[3 * line];
    const TCoeff o1 = g_aiT4[TRANSFORM_INVERSE][1][1] * src[line] + g_aiT4[TRANSFORM_INVERSE][3][1] * src[3 * line];
    const TCoeff e0 = g_aiT4[TRANSFORM_INVERSE][0][0] * src[0]    + g_aiT4[TRANSFORM_INVERSE][2][0] * src[2 * line];
    const TCoeff e1 = g_aiT4[TRANSFORM_INVERSE][0][1] * src[0]    + g_aiT4[TRANSFORM_INVERSE][2][1] * src[2 * line];

    dst[0] = Clip3(outputMinimum, outputMaximum, (e0 + o0 + add) >> shift);
    dst[1] = Clip3(outputMinimum, outputMaximum, (e1 + o1 + add) >> shift);
    dst[2] = Clip3(outputMinimum, outputMaximum, (e1 - o1 + add) >> shift);
    dst[3] = Clip3(outputMinimum, outputMaximum, (e0 - o0 + add) >> shift);

    src++;
    dst += 4;
  }
}

void partialButterfly8(const TCoeff* src, TCoeff* dst, Int shift, Int line)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[4], O[4];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 4; ++k)
    {
      E[k] = src[k] + src[7 - k];
      O[k] = src[k] - src[7 - k];
    }
    const TCoeff ee0 = E[0] + E[3];
    const TCoeff eo0 = E[0] - E[3];
    const TCoeff ee1 = E[1] + E[2];
    const TCoeff eo1 = E[1] - E[2];

    dst[0]        = (g_aiT8[TRANSFORM_FORWARD][0][0] * ee0 + g_aiT8[TRANSFORM_FORWARD][0][1] * ee1 + add) >> shift;
    dst[4 * line] = (g_aiT8[TRANSFORM_FORWARD][4][0] * ee0 + g_aiT8[TRANSFORM_FORWARD][4][1] * ee1 + add) >> shift;
    dst[2 * line] = (g_aiT8[TRANSFORM_FORWARD][2][0] * eo0 + g_aiT8[TRANSFORM_FORWARD][2][1] * eo1 + add) >> shift;
    dst[6 * line] = (g_aiT8[TRANSFORM_FORWARD][6][0] * eo0 + g_aiT8[TRANSFORM_FORWARD][6][1] * eo1 + add) >> shift;

    dst[1 * line] = (g_aiT8[TRANSFORM_FORWARD][1][0] * O[0] + g_aiT8[TRANSFORM_FORWARD][1][1] * O[1] +
                     g_aiT8[TRANSFORM_FORWARD][1][2] * O[2] + g_aiT8[TRANSFORM_FORWARD][1][3] * O[3] + add) >> shift;
    dst[3 * line] = (g_aiT8[TRANSFORM_FORWARD][3][0] * O[0] + g_aiT8[TRANSFORM_FORWARD][3][1] * O[1] +
                     g_aiT8[TRANSFORM_FORWARD][3][2] * O[2] + g_aiT8[TRANSFORM_FORWARD][3][3] * O[3] + add) >> shift;
    dst[5 * line] = (g_aiT8[TRANSFORM_FORWARD][5][0] * O[0] + g_aiT8[TRANSFORM_FORWARD][5][1] * O[1] +
                     g_aiT8[TRANSFORM_FORWARD][5][2] * O[2] + g_aiT8[TRANSFORM_FORWARD][5][3] * O[3] + add) >> shift;
    dst[7 * line] = (g_aiT8[TRANSFORM_FORWARD][7][0] * O[0] + g_aiT8[TRANSFORM_FORWARD][7][1] * O[1] +
                     g_aiT8[TRANSFORM_FORWARD][7][2] * O[2] + g_aiT8[TRANSFORM_FORWARD][7][3] * O[3] + add) >> shift;

    src += 8;
    dst++;
  }
}

void partialButterflyInverse8(const TCoeff* src, TCoeff* dst, Int shift, Int line,
                              TCoeff outputMinimum, TCoeff outputMaximum)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[4], O[4], EE[2], EO[2];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 4; ++k)
    {
      O[k] = g_aiT8[TRANSFORM_INVERSE][1][k] * src[line]     + g_aiT8[TRANSFORM_INVERSE][3][k] * src[3 * line] +
             g_aiT8[TRANSFORM_INVERSE][5][k] * src[5 * line] + g_aiT8[TRANSFORM_INVERSE][7][k] * src[7 * line];
    }

    EO[0] = g_aiT8[TRANSFORM_INVERSE][2][0] * src[2 * line] + g_aiT8[TRANSFORM_INVERSE][6][0] * src[6 * line];
    EO[1] = g_aiT8[TRANSFORM_INVERSE][2][1] * src[2 * line] + g_aiT8[TRANSFORM_INVERSE][6][1] * src[6 * line];
    EE[0] = g_aiT8[TRANSFORM_INVERSE][0][0] * src[0]        + g_aiT8[TRANSFORM_INVERSE][4][0] * src[4 * line];
    EE[1] = g_aiT8[TRANSFORM_INVERSE][0][1] * src[0]        + g_aiT8[TRANSFORM_INVERSE][4][1] * src[4 * line];

    E[0] = EE[0] + EO[0];
    E[3] = EE[0] - EO[0];
    E[1] = EE[1] + EO[1];
    E[2] = EE[1] - EO[1];
    for (Int k = 0; k < 4; ++k)
    {
      dst[k]     = Clip3(outputMinimum, outputMaximum, (E[k] + O[k] + add) >> shift);
      dst[k + 4] = Clip3(outputMinimum, outputMaximum, (E[3 - k] - O[3 - k] + add) >> shift);
    }
    src++;
    dst += 8;
  }
}

void partialButterfly16(const TCoeff* src, TCoeff* dst, Int shift, Int line)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[8], O[8], EE[4], EO[4];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 8; ++k)
    {
      E[k] = src[k] + src[15 - k];
      O[k] = src[k] - src[15 - k];
    }
    for (Int k = 0; k < 4; ++k)
    {
      EE[k] = E[k] + E[7 - k];
      EO[k] = E[k] - E[7 - k];
    }
    const TCoeff eee0 = EE[0] + EE[3];
    const TCoeff eeo0 = EE[0] - EE[3];
    const TCoeff eee1 = EE[1] + EE[2];
    const TCoeff eeo1 = EE[1] - EE[2];

    dst[0]         = (g_aiT16[TRANSFORM_FORWARD][0][0]  * eee0 + g_aiT16[TRANSFORM_FORWARD][0][1]  * eee1 + add) >> shift;
    dst[8 * line]  = (g_aiT16[TRANSFORM_FORWARD][8][0]  * eee0 + g_aiT16[TRANSFORM_FORWARD][8][1]  * eee1 + add) >> shift;
    dst[4 * line]  = (g_aiT16[TRANSFORM_FORWARD][4][0]  * eeo0 + g_aiT16[TRANSFORM_FORWARD][4][1]  * eeo1 + add) >> shift;
    dst[12 * line] = (g_aiT16[TRANSFORM_FORWARD][12][0] * eeo0 + g_aiT16[TRANSFORM_FORWARD][12][1] * eeo1 + add) >> shift;

    for (Int k = 2; k < 16; k += 4)
    {
      dst[k * line] = (g_aiT16[TRANSFORM_FORWARD][k][0] * EO[0] + g_aiT16[TRANSFORM_FORWARD][k][1] * EO[1] +
                       g_aiT16[TRANSFORM_FORWARD][k][2] * EO[2] + g_aiT16[TRANSFORM_FORWARD][k][3] * EO[3] + add) >> shift;
    }

    for (Int k = 1; k < 16; k += 2)
    {
      dst[k * line] = (g_aiT16[TRANSFORM_FORWARD][k][0] * O[0] + g_aiT16[TRANSFORM_FORWARD][k][1] * O[1] +
                       g_aiT16[TRANSFORM_FORWARD][k][2] * O[2] + g_aiT16[TRANSFORM_FORWARD][k][3] * O[3] +
                       g_aiT16[TRANSFORM_FORWARD][k][4] * O[4] + g_aiT16[TRANSFORM_FORWARD][k][5] * O[5] +
                       g_aiT16[TRANSFORM_FORWARD][k][6] * O[6] + g_aiT16[TRANSFORM_FORWARD][k][7] * O[7] + add) >> shift;
    }

    src += 16;
    dst++;
  }
}

void partialButterflyInverse16(const TCoeff* src, TCoeff* dst, Int shift, Int line,
                               TCoeff outputMinimum, TCoeff outputMaximum)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[8], O[8], EE[4], EO[4], EEE[2], EEO[2];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 8; ++k)
    {
      O[k] = g_aiT16[TRANSFORM_INVERSE][1][k]  * src[line]      + g_aiT16[TRANSFORM_INVERSE][3][k]  * src[3 * line] +
             g_aiT16[TRANSFORM_INVERSE][5][k]  * src[5 * line]  + g_aiT16[TRANSFORM_INVERSE][7][k]  * src[7 * line] +
             g_aiT16[TRANSFORM_INVERSE][9][k]  * src[9 * line]  + g_aiT16[TRANSFORM_INVERSE][11][k] * src[11 * line] +
             g_aiT16[TRANSFORM_INVERSE][13][k] * src[13 * line] + g_aiT16[TRANSFORM_INVERSE][15][k] * src[15 * line];
    }
    for (Int k = 0; k < 4; ++k)
    {
      EO[k] = g_aiT16[TRANSFORM_INVERSE][2][k]  * src[2 * line]  + g_aiT16[TRANSFORM_INVERSE][6][k]  * src[6 * line] +
              g_aiT16[TRANSFORM_INVERSE][10][k] * src[10 * line] + g_aiT16[TRANSFORM_INVERSE][14][k] * src[14 * line];
    }
    EEO[0] = g_aiT16[TRANSFORM_INVERSE][4][0] * src[4 * line] + g_aiT16[TRANSFORM_INVERSE][12][0] * src[12 * line];
    EEE[0] = g_aiT16[TRANSFORM_INVERSE][0][0] * src[0]        + g_aiT16[TRANSFORM_INVERSE][8][0]  * src[8 * line];
    EEO[1] = g_aiT16[TRANSFORM_INVERSE][4][1] * src[4 * line] + g_aiT16[TRANSFORM_INVERSE][12][1] * src[12 * line];
    EEE[1] = g_aiT16[TRANSFORM_INVERSE][0][1] * src[0]        + g_aiT16[TRANSFORM_INVERSE][8][1]  * src[8 * line];

    for (Int k = 0; k < 2; ++k)
    {
      EE[k]     = EEE[k] + EEO[k];
      EE[k + 2] = EEE[1 - k] - EEO[1 - k];
    }
    for (Int k = 0; k < 4; ++k)
    {
      E[k]     = EE[k] + EO[k];
      E[k + 4] = EE[3 - k] - EO[3 - k];
    }
    for (Int k = 0; k < 8; ++k)
    {
      dst[k]     = Clip3(outputMinimum, outputMaximum, (E[k] + O[k] + add) >> shift);
      dst[k + 8] = Clip3(outputMinimum, outputMaximum, (E[7 - k] - O[7 - k] + add) >> shift);
    }
    src++;
    dst += 16;
  }
}

void partialButterfly32(const TCoeff* src, TCoeff* dst, Int shift, Int line)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[16], O[16], EE[8], EO[8], EEE[4], EEO[4];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 16; ++k)
    {
      E[k] = src[k] + src[31 - k];
      O[k] = src[k] - src[31 - k];
    }
    for (Int k = 0; k < 8; ++k)
    {
      EE[k] = E[k] + E[15 - k];
      EO[k] = E[k] - E[15 - k];
    }
    for (Int k = 0; k < 4; ++k)
    {
      EEE[k] = EE[k] + EE[7 - k];
      EEO[k] = EE[k] - EE[7 - k];
    }
    const TCoeff eeee0 = EEE[0] + EEE[3];
    const TCoeff eeeo0 = EEE[0] - EEE[3];
    const TCoeff eeee1 = EEE[1] + EEE[2];
    const TCoeff eeeo1 = EEE[1] - EEE[2];

    dst[0]         = (g_aiT32[TRANSFORM_FORWARD][0][0]  * eeee0 + g_aiT32[TRANSFORM_FORWARD][0][1]  * eeee1 + add) >> shift;
    dst[16 * line] = (g_aiT32[TRANSFORM_FORWARD][16][0] * eeee0 + g_aiT32[TRANSFORM_FORWARD][16][1] * eeee1 + add) >> shift;
    dst[8 * line]  = (g_aiT32[TRANSFORM_FORWARD][8][0]  * eeeo0 + g_aiT32[TRANSFORM_FORWARD][8][1]  * eeeo1 + add) >> shift;
    dst[24 * line] = (g_aiT32[TRANSFORM_FORWARD][24][0] * eeeo0 + g_aiT32[TRANSFORM_FORWARD][24][1] * eeeo1 + add) >> shift;

    for (Int k = 4; k < 32; k += 8)
    {
      dst[k * line] = (g_aiT32[TRANSFORM_FORWARD][k][0] * EEO[0] + g_aiT32[TRANSFORM_FORWARD][k][1] * EEO[1] +
                       g_aiT32[TRANSFORM_FORWARD][k][2] * EEO[2] + g_aiT32[TRANSFORM_FORWARD][k][3] * EEO[3] + add) >> shift;
    }
    for (Int k = 2; k < 32; k += 4)
    {
      dst[k * line] = (g_aiT32[TRANSFORM_FORWARD][k][0] * EO[0] + g_aiT32[TRANSFORM_FORWARD][k][1] * EO[1] +
                       g_aiT32[TRANSFORM_FORWARD][k][2] * EO[2] + g_aiT32[TRANSFORM_FORWARD][k][3] * EO[3] +
                       g_aiT32[TRANSFORM_FORWARD][k][4] * EO[4] + g_aiT32[TRANSFORM_FORWARD][k][5] * EO[5] +
                       g_aiT32[TRANSFORM_FORWARD][k][6] * EO[6] + g_aiT32[TRANSFORM_FORWARD][k][7] * EO[7] + add) >> shift;
    }
    for (Int k = 1; k < 32; k += 2)
    {
      dst[k * line] = (g_aiT32[TRANSFORM_FORWARD][k][0]  * O[0]  + g_aiT32[TRANSFORM_FORWARD][k][1]  * O[1]  +
                       g_aiT32[TRANSFORM_FORWARD][k][2]  * O[2]  + g_aiT32[TRANSFORM_FORWARD][k][3]  * O[3]  +
                       g_aiT32[TRANSFORM_FORWARD][k][4]  * O[4]  + g_aiT32[TRANSFORM_FORWARD][k][5]  * O[5]  +
                       g_aiT32[TRANSFORM_FORWARD][k][6]  * O[6]  + g_aiT32[TRANSFORM_FORWARD][k][7]  * O[7]  +
                       g_aiT32[TRANSFORM_FORWARD][k][8]  * O[8]  + g_aiT32[TRANSFORM_FORWARD][k][9]  * O[9]  +
                       g_aiT32[TRANSFORM_FORWARD][k][10] * O[10] + g_aiT32[TRANSFORM_FORWARD][k][11] * O[11] +
                       g_aiT32[TRANSFORM_FORWARD][k][12] * O[12] + g_aiT32[TRANSFORM_FORWARD][k][13] * O[13] +
                       g_aiT32[TRANSFORM_FORWARD][k][14] * O[14] + g_aiT32[TRANSFORM_FORWARD][k][15] * O[15] + add) >> shift;
    }

    src += 32;
    dst++;
  }
}

void partialButterflyInverse32(const TCoeff* src, TCoeff* dst, Int shift, Int line,
                               TCoeff outputMinimum, TCoeff outputMaximum)
{
  const TCoeff add = (shift > 0) ? (1 << (shift - 1)) : 0;
  TCoeff E[16], O[16], EE[8], EO[8], EEE[4], EEO[4], EEEE[2], EEEO[2];

  for (Int j = 0; j < line; ++j)
  {
    for (Int k = 0; k < 16; ++k)
    {
      O[k] = g_aiT32[TRANSFORM_INVERSE][1][k]  * src[line]      + g_aiT32[TRANSFORM_INVERSE][3][k]  * src[3 * line] +
             g_aiT32[TRANSFORM_INVERSE][5][k]  * src[5 * line]  + g_aiT32[TRANSFORM_INVERSE][7][k]  * src[7 * line] +
             g_aiT32[TRANSFORM_INVERSE][9][k]  * src[9 * line]  + g_aiT32[TRANSFORM_INVERSE][11][k] * src[11 * line] +
             g_aiT32[TRANSFORM_INVERSE][13][k] * src[13 * line] + g_aiT32[TRANSFORM_INVERSE][15][k] * src[15 * line] +
             g_aiT32[TRANSFORM_INVERSE][17][k] * src[17 * line] + g_aiT32[TRANSFORM_INVERSE][19][k] * src[19 * line] +
             g_aiT32[TRANSFORM_INVERSE][21][k] * src[21 * line] + g_aiT32[TRANSFORM_INVERSE][23][k] * src[23 * line] +
             g_aiT32[TRANSFORM_INVERSE][25][k] * src[25 * line] + g_aiT32[TRANSFORM_INVERSE][27][k] * src[27 * line] +
             g_aiT32[TRANSFORM_INVERSE][29][k] * src[29 * line] + g_aiT32[TRANSFORM_INVERSE][31][k] * src[31 * line];
    }
    for (Int k = 0; k < 8; ++k)
    {
      EO[k] = g_aiT32[TRANSFORM_INVERSE][2][k]  * src[2 * line]  + g_aiT32[TRANSFORM_INVERSE][6][k]  * src[6 * line] +
              g_aiT32[TRANSFORM_INVERSE][10][k] * src[10 * line] + g_aiT32[TRANSFORM_INVERSE][14][k] * src[14 * line] +
              g_aiT32[TRANSFORM_INVERSE][18][k] * src[18 * line] + g_aiT32[TRANSFORM_INVERSE][22][k] * src[22 * line] +
              g_aiT32[TRANSFORM_INVERSE][26][k] * src[26 * line] + g_aiT32[TRANSFORM_INVERSE][30][k] * src[30 * line];
    }
    for (Int k = 0; k < 4; ++k)
    {
      EEO[k] = g_aiT32[TRANSFORM_INVERSE][4][k]  * src[4 * line]  + g_aiT32[TRANSFORM_INVERSE][12][k] * src[12 * line] +
               g_aiT32[TRANSFORM_INVERSE][20][k] * src[20 * line] + g_aiT32[TRANSFORM_INVERSE][28][k] * src[28 * line];
    }
    EEEO[0] = g_aiT32[TRANSFORM_INVERSE][8][0] * src[8 * line] + g_aiT32[TRANSFORM_INVERSE][24][0] * src[24 * line];
    EEEO[1] = g_aiT32[TRANSFORM_INVERSE][8][1] * src[8 * line] + g_aiT32[TRANSFORM_INVERSE][24][1] * src[24 * line];
    EEEE[0] = g_aiT32[TRANSFORM_INVERSE][0][0] * src[0]        + g_aiT32[TRANSFORM_INVERSE][16][0] * src[16 * line];
    EEEE[1] = g_aiT32[TRANSFORM_INVERSE][0][1] * src[0]        + g_aiT32[TRANSFORM_INVERSE][16][1] * src[16 * line];

    EEE[0] = EEEE[0] + EEEO[0];
    EEE[3] = EEEE[0] - EEEO[0];
    EEE[1] = EEEE[1] + EEEO[1];
    EEE[2] = EEEE[1] - EEEO[1];
    for (Int k = 0; k < 4; ++k)
    {
      EE[k]     = EEE[k] + EEO[k];
      EE[k + 4] = EEE[3 - k] - EEO[3 - k];
    }
    for (Int k = 0; k < 8; ++k)
    {
      E[k]     = EE[k] + EO[k];
      E[k + 8] = EE[7 - k] - EO[7 - k];
    }
    for (Int k = 0; k < 16; ++k)
    {
      dst[k]      = Clip3(outputMinimum, outputMaximum, (E[k] + O[k] + add) >> shift);
      dst[k + 16] = Clip3(outputMinimum, outputMaximum, (E[15 - k] - O[15 - k] + add) >> shift);
    }
    src++;
    dst += 32;
  }
}

void transformForward2DCore(Int bitDepth, const TCoeff* block, TCoeff* coeff, Int width, Int height,
                            bool useDST, Int maxLog2TrDynamicRange)
{
  const Int matrixShift = g_transformMatrixShift[TRANSFORM_FORWARD];
  const Int shift1st = ((g_aucConvertToBit[width] + 2) + bitDepth + matrixShift) - maxLog2TrDynamicRange;
  const Int shift2nd = (g_aucConvertToBit[height] + 2) + matrixShift;

  assert(shift1st >= 0);
  assert(shift2nd >= 0);

  TCoeff tmp[MAX_TU_SIZE * MAX_TU_SIZE];

  switch (width)
  {
    case 4:
      if ((height == 4) && useDST) fastForwardDst(block, tmp, shift1st);
      else                         partialButterfly4(block, tmp, shift1st, height);
      break;
    case 8:  partialButterfly8(block, tmp, shift1st, height);  break;
    case 16: partialButterfly16(block, tmp, shift1st, height); break;
    case 32: partialButterfly32(block, tmp, shift1st, height); break;
    default:
      assert(0);
      std::exit(1);
  }

  switch (height)
  {
    case 4:
      if ((width == 4) && useDST) fastForwardDst(tmp, coeff, shift2nd);
      else                        partialButterfly4(tmp, coeff, shift2nd, width);
      break;
    case 8:  partialButterfly8(tmp, coeff, shift2nd, width);  break;
    case 16: partialButterfly16(tmp, coeff, shift2nd, width); break;
    case 32: partialButterfly32(tmp, coeff, shift2nd, width); break;
    default:
      assert(0);
      std::exit(1);
  }
}

void transformInverse2DCore(Int bitDepth, const TCoeff* coeff, TCoeff* block, Int width, Int height,
                            bool useDST, Int maxLog2TrDynamicRange)
{
  const Int matrixShift = g_transformMatrixShift[TRANSFORM_INVERSE];
  const Int shift1st = matrixShift + 1;
  const Int shift2nd = (matrixShift + maxLog2TrDynamicRange - 1) - bitDepth;
  const TCoeff clipMin = -(1 << maxLog2TrDynamicRange);
  const TCoeff clipMax = (1 << maxLog2TrDynamicRange) - 1;
  const TCoeff pelMin = std::numeric_limits<Pel>::min();
  const TCoeff pelMax = std::numeric_limits<Pel>::max();

  assert(shift1st >= 0);
  assert(shift2nd >= 0);

  TCoeff tmp[MAX_TU_SIZE * MAX_TU_SIZE];

  switch (height)
  {
    case 4:
      if ((width == 4) && useDST) fastInverseDst(coeff, tmp, shift1st, clipMin, clipMax);
      else                        partialButterflyInverse4(coeff, tmp, shift1st, width, clipMin, clipMax);
      break;
    case 8:  partialButterflyInverse8(coeff, tmp, shift1st, width, clipMin, clipMax);  break;
    case 16: partialButterflyInverse16(coeff, tmp, shift1st, width, clipMin, clipMax); break;
    case 32: partialButterflyInverse32(coeff, tmp, shift1st, width, clipMin, clipMax); break;
    default:
      assert(0);
      std::exit(1);
  }

  switch (width)
  {
    case 4:
      if ((height == 4) && useDST) fastInverseDst(tmp, block, shift2nd, pelMin, pelMax);
      else                         partialButterflyInverse4(tmp, block, shift2nd, height, pelMin, pelMax);
      break;
    case 8:  partialButterflyInverse8(tmp, block, shift2nd, height, pelMin, pelMax);  break;
    case 16: partialButterflyInverse16(tmp, block, shift2nd, height, pelMin, pelMax); break;
    case 32: partialButterflyInverse32(tmp, block, shift2nd, height, pelMin, pelMax); break;
    default:
      assert(0);
      std::exit(1);
  }
}
constexpr bool isValidTuSize(Int s)
{
  return s == 4 || s == 8 || s == 16 || s == 32;
}
} // namespace

void forwardTransform2D(Int channelBitDepth, bool useDST, CPelBuf residual, CoeffBuf transformed,
                        Int maxLog2TrDynamicRange)
{
  const Int width = residual.width;
  const Int height = residual.height;
  if (!isValidTuSize(width) || !isValidTuSize(height)
      || transformed.width != residual.width || transformed.height != residual.height
      || transformed.stride != UInt(width))
  {
    throw std::invalid_argument("Unsupported transform block geometry");
  }

  TCoeff block[MAX_TU_SIZE * MAX_TU_SIZE]{};
  for (Int y = 0; y < height; ++y)
  {
    for (Int x = 0; x < width; ++x)
    {
      block[(y * width) + x] = residual.at(x, y);
    }
  }
  transformForward2DCore(channelBitDepth, block, transformed.buf, width, height, useDST, maxLog2TrDynamicRange);
}

void inverseTransform2D(Int channelBitDepth, bool useDST, CCoeffBuf transformed, PelBuf residual,
                        Int maxLog2TrDynamicRange)
{
  const Int width = residual.width;
  const Int height = residual.height;
  if (!isValidTuSize(width) || !isValidTuSize(height)
      || transformed.width != residual.width || transformed.height != residual.height
      || transformed.stride != UInt(width))
  {
    throw std::invalid_argument("Unsupported transform block geometry");
  }

  TCoeff block[MAX_TU_SIZE * MAX_TU_SIZE];
  transformInverse2DCore(channelBitDepth, transformed.buf, block, width, height, useDST, maxLog2TrDynamicRange);
  for (Int y = 0; y < height; ++y)
  {
    for (Int x = 0; x < width; ++x)
    {
      residual.at(x, y) = Pel(block[(y * width) + x]);
    }
  }
}

void forwardTransformSkip(CPelBuf residual, CoeffBuf transformed, Int transformShift, bool rotateResidual)
{
  const UInt width = residual.width;
  const UInt height = residual.height;
  const UInt sizeMinus1 = (width * height) - 1;
  assert(transformed.width == residual.width && transformed.height == residual.height);
  assert(transformed.stride == width);

  if (transformShift >= 0)
  {
    for (UInt y = 0, coefficientIndex = 0; y < height; ++y)
    {
      for (UInt x = 0; x < width; ++x, ++coefficientIndex)
      {
        const UInt dstIdx = rotateResidual ? (sizeMinus1 - coefficientIndex) : coefficientIndex;
        transformed.buf[dstIdx] = TCoeff(residual.at(x, y)) * (TCoeff(1) << transformShift);
      }
    }
  }
  else
  {
    const Int shiftNeg = -transformShift;
    const TCoeff offset = 1 << (shiftNeg - 1);
    for (UInt y = 0, coefficientIndex = 0; y < height; ++y)
    {
      for (UInt x = 0; x < width; ++x, ++coefficientIndex)
      {
        const UInt dstIdx = rotateResidual ? (sizeMinus1 - coefficientIndex) : coefficientIndex;
        transformed.buf[dstIdx] = (TCoeff(residual.at(x, y)) + offset) >> shiftNeg;
      }
    }
  }
}

void inverseTransformSkip(CCoeffBuf transformed, PelBuf residual, Int transformShift, bool rotateResidual)
{
  const UInt width = residual.width;
  const UInt height = residual.height;
  const UInt sizeMinus1 = (width * height) - 1;
  assert(transformed.width == residual.width && transformed.height == residual.height);
  assert(transformed.stride == width);

  if (transformShift >= 0)
  {
    const TCoeff offset = (transformShift == 0) ? 0 : (1 << (transformShift - 1));
    for (UInt y = 0, coefficientIndex = 0; y < height; ++y)
    {
      for (UInt x = 0; x < width; ++x, ++coefficientIndex)
      {
        const UInt srcIdx = rotateResidual ? (sizeMinus1 - coefficientIndex) : coefficientIndex;
        residual.at(x, y) = Pel((transformed.buf[srcIdx] + offset) >> transformShift);
      }
    }
  }
  else
  {
    const Int shiftNeg = -transformShift;
    for (UInt y = 0, coefficientIndex = 0; y < height; ++y)
    {
      for (UInt x = 0; x < width; ++x, ++coefficientIndex)
      {
        const UInt srcIdx = rotateResidual ? (sizeMinus1 - coefficientIndex) : coefficientIndex;
        residual.at(x, y) = Pel(transformed.buf[srcIdx] * (TCoeff(1) << shiftNeg));
      }
    }
  }
}
