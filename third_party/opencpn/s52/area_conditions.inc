// 固定 OpenCPN 5.14.2 的原函数，来源与适配见同目录 README。

/******************************************************************************
 *
 * Project:  OpenCPN
 * Purpose:  S52 Conditional Symbology Library
 * Author:   David Register, Sylvain Duclos
 *
 ***************************************************************************
 *   Copyright (C) 2010 by David S. Register   *
 *
 *   Copyright (C) 2000-2001  Sylvain Duclos
 *   sylvain_duclos@yahoo.com
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301,  USA.             *
 ***************************************************************************
 *
 */

#define LISTSIZE 32

static int _parseList(const char *str_in, char *buf, int buf_size)
// Put a string of comma delimited number in an array (buf).
// Return: the number of value in buf.
// Assume: - number < 256,
//         - list size less than buf_size .
// Note: buf is \0 terminated for strpbrk().
{
  char *str = (char *)str_in;
  int i = 0;

  if (NULL != str && *str != '\0') {
    do {
      if (i >= LISTSIZE - 1) {
        printf("OVERFLOW --value in list lost!!\n");
        break;
      }

      /*
      if (255 <  (unsigned char) atoi(str)) {
          PRINTF("value overflow (>255)\n");
          exit(0);
      }
      */

      buf[i++] = (unsigned char)atoi(str);

      while (isdigit(*str)) str++;  // next

    } while (*str++ != '\0');  // skip ',' or exit
  }

  buf[i] = '\0';

  return i;
}

wxString *CSQUALIN01(S57Obj *obj)
// Remarks: The attribute QUAPOS, which identifies low positional accuracy, is
// attached only to the spatial component(s) of an object.
//
// A line object may be composed of more than one spatial object.
//
// This procedure looks at each of the spatial
// objects, and symbolizes the line according to the positional accuracy.
{
  wxString qualino1;
  int quapos = 0;
  bool bquapos = GetIntAttr(obj, "QUAPOS", quapos);
  const char *line = NULL;

  if (bquapos) {
    if (2 <= quapos && quapos < 10) line = "LC(LOWACC21)";
  } else {
    if (!strncmp("COALNE", obj->FeatureName, 6)) {
      int conrad;
      bool bconrad = GetIntAttr(obj, "CONRAD", conrad);

      if (bconrad) {
        if (1 == conrad)
          line = "LS(SOLD,3,CHMGF);LS(SOLD,1,CSTLN)";
        else
          line = "LS(SOLD,1,CSTLN)";
      } else
        line = "LS(SOLD,1,CSTLN)";

    } else  // LNDARE
      line = "LS(SOLD,1,CSTLN)";
  }

  if (NULL != line) qualino1.Append(wxString(line, wxConvUTF8));

  qualino1.Append('\037');

  wxString *r = new wxString(qualino1);

  /*    char *r = (char *)malloc(qualino1.Len() + 1);
      strcpy(r, qualino1.mb_str());
  */
  return r;
}

wxString *CSQUAPNT01(S57Obj *obj)
// Remarks: The attribute QUAPOS, which identifies low positional accuracy, is
// attached only to the spatial component(s) of an object.
//
// This procedure retrieves any QUALTY (ne QUAPOS) attributes, and returns the
// appropriate symbols to the calling procedure.

{
  wxString quapnt01;
  int accurate = TRUE;
  int qualty = 10;
  bool bquapos = GetIntAttr(obj, "QUAPOS", qualty);

  if (bquapos) {
    if (2 <= qualty && qualty < 10) accurate = FALSE;
  }

  if (!accurate) {
    switch (qualty) {
      case 4:
        quapnt01.Append(_T(";SY(QUAPOS01)"));
        break;  // "PA"
      case 5:
        quapnt01.Append(_T(";SY(QUAPOS02)"));
        break;  // "PD"
      case 7:
      case 8:
        quapnt01.Append(_T(";SY(QUAPOS03)"));
        break;  // "REP"
      default:
        quapnt01.Append(_T(";SY(LOWACC03)"));
        break;  // "?"
    }
  }

  quapnt01.Append('\037');

  wxString *r = new wxString;

  *r = quapnt01;

  /*    char *r = (char *)malloc(quapnt01.Len() + 1);
      strcpy(r, quapnt01.mb_str());
  */
  return r;
}

static void *QUAPOS01(void *param)
// Remarks: The attribute QUAPOS, which identifies low positional accuracy, is
// attached to the spatial object, not the feature object. In OpenCPN
// implementation, QUAPOS of Point Objects has been converted to QUALTY
// attribute of object.
//
// This procedure passes the object to procedure QUALIN01 or QUAPNT01,
// which traces back to the spatial object, retrieves any QUAPOS attributes,
// and returns the appropriate symbolization to QUAPOS01.
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  wxString *q = NULL;

  if (GEO_LINE == obj->Primitive_type)
    q = CSQUALIN01(obj);

  else
    q = CSQUAPNT01(obj);

  char *r = (char *)malloc(q->Len() + 1);
  strcpy(r, q->mb_str());

  delete q;

  return r;
}

static void *SLCONS03(void *param)

// Remarks: Shoreline construction objects which have a QUAPOS attribute on
// their
// spatial component indicating that their position is unreliable are symbolized
// by a special linestyle in the place of the varied linestyles normally used.
// Otherwise this procedure applies the normal symbolization.
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  wxString slcons03;

  bool bvalstr;
  int ival;

  const char *cmdw = NULL;  // command word

  int quapos;
  bool bquapos = GetIntAttr(obj, "QUAPOS", quapos);

  if (GEO_POINT == obj->Primitive_type) {
    if (bquapos) {
      if (2 <= quapos && quapos < 10) cmdw = "SY(LOWACC01)";
    }
  } else {
    // This instruction not found in PLIB 3.4, but seems to appear in later PLIB
    // implementations by commercial ECDIS providers, so.....
    if (GEO_AREA == obj->Primitive_type) {
      slcons03 = _T("AP(CROSSX01);");
    }

    // GEO_LINE and GEO_AREA are the same
    if (bquapos) {
      if (2 <= quapos && quapos < 10) cmdw = "LC(LOWACC01)";
    } else {
      bvalstr = GetIntAttr(obj, "CONDTN", ival);

      if (bvalstr && (1 == ival || 2 == ival))
        cmdw = "LS(DASH,1,CSTLN)";
      else {
        ival = 0;
        bvalstr = GetIntAttr(obj, "CATSLC", ival);

        if (bvalstr &&
            (6 == ival || 15 == ival || 16 == ival))  // Some sort of wharf
          cmdw = "LS(SOLD,4,CSTLN)";
        else {
          bvalstr = GetIntAttr(obj, "WATLEV", ival);

          if (bvalstr && 2 == ival)
            cmdw = "LS(SOLD,2,CSTLN)";
          else if (bvalstr && (3 == ival || 4 == ival))
            cmdw = "LS(DASH,2,CSTLN)";
          else
            cmdw = "LS(SOLD,2,CSTLN)";  // default
        }
      }
    }
  }

  // WARNING: not explicitly specified in S-52 !!
  // FIXME:this is to put AC(DEPIT) --intertidal area
  // Could this be bug in OGR ?
  /*
  if (AREAS_T == S57_getObjtype(geo)) {
      GString    *seabed01  = NULL;
      GString    *drval1str = S57_getAttVal(geo, "DRVAL1");
      double      drval1    = (NULL == drval1str)? -UNKNOWN :
  atof(drval1str->str); GString    *drval2str = S57_getAttVal(geo, "DRVAL2");
      double      drval2    = (NULL == drval2str)? -UNKNOWN :
  atof(drval2str->str);
      // NOTE: change sign of infinity (minus) to get out of bound in seabed01


      PRINTF("***********drval1=%f drval2=%f \n", drval1, drval2);
      seabed01 = _SEABED01(drval1, drval2);
      slcons03 = g_string_new(seabed01->str);
      g_string_free(seabed01, TRUE);

  }
  */

  if (NULL != cmdw) slcons03.Append(wxString(cmdw, wxConvUTF8));

  //      Match CM93 CMAPECS presentation?
  /*
      if (GEO_AREA == obj->Primitive_type)
            slcons03.Append(_T(";AC(LANDA)"));
  */

  slcons03.Append('\037');

  char *r = (char *)malloc(slcons03.Len() + 1);
  strcpy(r, slcons03.mb_str());

  return r;
}

static void *RESARE02(void *param)
// Remarks: A list-type attribute is used because an area of the object class
// RESARE may have more than one category (CATREA). For example an inshore
// traffic zone might also have fishing and anchoring prohibition and a
// prohibited area might also be a bird sanctuary or a mine field.
//
// This conditional procedure is set up to ensure that the categories of most
// importance to safe navigation are prominently symbolized, and to pass on
// all given information with minimum clutter. Only the most significant
// restriction is symbolized, and an indication of further limitations is given
// by a subscript "!" or "I". Further details are given under conditional
// symbology procedure RESTRN01
//
// Other object classes affected by attribute RESTRN are handled by
// conditional symbology procedure RESTRN01.
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  wxString resare02;

  wxString *restrnstr = GetStringAttrWXS(obj, "RESTRN");
  //    GString *restrnstr        = S57_getAttVal(geo, "RESTRN");

  char restrn[LISTSIZE] = {'\0'};
  //    GString *catreastr        = S57_getAttVal(geo, "CATREA");
  wxString *catreastr = GetStringAttrWXS(obj, "CATREA");

  char catrea[LISTSIZE] = {'\0'};
  wxString symb;
  wxString line;
  wxString prio;

  if (NULL != catreastr)
    _parseList(catreastr->mb_str(), catrea, sizeof(catrea));

  if (NULL != restrnstr) {
    _parseList(restrnstr->mb_str(), restrn, sizeof(restrn));

    if (strpbrk(restrn, "\007\010\016")) {  // entry restrictions
      // Continuation A
      if (strpbrk(restrn,
                  "\001\002\003\004\005\006"))  // anchoring, fishing, trawling
        symb = _T(";SY(ENTRES61)");
      else {
        if (NULL != catreastr &&
            strpbrk(catrea, "\001\010\011\014\016\023\025\031"))
          symb = _T(";SY(ENTRES61)");
        else {
          if (strpbrk(restrn, "\011\012\013\014\015"))
            symb = _T(";SY(ENTRES71)");
          else {
            if (NULL != catreastr &&
                strpbrk(catrea, "\004\005\006\007\012\022\024\026\027\030"))
              symb = _T(";SY(ENTRES71)");
            else
              symb = _T(";SY(ENTRES51)");
          }
        }
      }

      if (TRUE == S52_getMarinerParam(S52_MAR_SYMBOLIZED_BND))
        line = _T(";LC(RESARE51)");
      else
        line = _T( ";LS(DASH,2,CHMGD)");

      prio = _T(";OP(6---)");  // display prio set to 6

    } else {
      if (strpbrk(restrn, "\001\002")) {  // anchoring
        // Continuation B
        if (strpbrk(restrn, "\003\004\005\006"))
          symb = _T(";SY(ACHRES61)");
        else {
          if (NULL != catreastr &&
              strpbrk(catrea, "\001\010\011\014\016\023\025\031"))
            symb = _T(";SY(ACHRES61)");
          else {
            if (strpbrk(restrn, "\011\012\013\014\015"))
              symb = _T(";SY(ACHRES71)");
            else {
              if (NULL != catreastr &&
                  strpbrk(catrea, "\004\005\006\007\012\022\024\026\027\030"))
                symb = _T( ";SY(ACHRES71)");
              else
                symb = _T(";SY(RESTRN51)");
            }
          }
        }

        if (TRUE == S52_getMarinerParam(S52_MAR_SYMBOLIZED_BND))
          line = _T(";LC(RESARE51)");  // could be ACHRES51 when _drawLC is
                                       // implemented fully
        else
          line = _T(";LS(DASH,2,CHMGD)");

        prio = _T(";OP(6---)");  // display prio set to 6

      } else {
        if (strpbrk(restrn, "\003\004\005\006")) {  // fishing/trawling
          // Continuation C
          if (NULL != catreastr &&
              strpbrk(catrea, "\001\010\011\014\016\023\025\031"))
            symb = _T(";SY(FSHRES51)");
          else {
            if (strpbrk(restrn, "\011\012\013\014\015"))
              symb = _T(";SY(FSHRES71)");
            else {
              if (NULL != catreastr &&
                  strpbrk(catrea, "\004\005\006\007\012\022\024\026\027\030"))
                symb = _T(";SY(FSHRES71)");
              else
                symb = _T(";SY(FSHRES51)");
            }
          }

          if (TRUE == S52_getMarinerParam(S52_MAR_SYMBOLIZED_BND))
            line = _T(";LC(FSHRES51)");
          else
            line = _T(";LS(DASH,2,CHMGD)");

          prio = _T(";OP(6---)");  // display prio set to 6

        } else {
          if (strpbrk(restrn,
                      "\011\012\013\014\015"))  // diving, dredging, waking...
            symb = _T(";SY(INFARE51)");
          else
            symb = _T(";SY(RSRDEF51)");

          if (TRUE == S52_getMarinerParam(S52_MAR_SYMBOLIZED_BND))
            line = _T(";LC(CTYARE51)");
          else
            line = _T(";LS(DASH,2,CHMGD)");
        }
        //  Todo more for s57 3.1  Look at caris catalog ATTR::RESARE
      }
    }
  } else {
    // Continuation D
    if (NULL != catreastr) {
      if (strpbrk(catrea, "\001\010\011\014\016\023\025\031")) {
        if (strpbrk(catrea, "\004\005\006\007\012\022\024\026\027\030"))
          symb = _T(";SY(CTYARE71)");
        else
          symb = _T(";SY(CTYARE51)");
      } else {
        if (strpbrk(catrea, "\004\005\006\007\012\022\024\026\027\030"))
          symb = _T(";SY(INFARE51)");
        else
          symb = _T(";SY(RSRDEF51)");
      }
    } else
      symb = _T(";SY(RSRDEF51)");

    if (TRUE == S52_getMarinerParam(S52_MAR_SYMBOLIZED_BND))
      line = _T(";LC(CTYARE51)");
    else
      line = _T(";LS(DASH,2,CHMGD)");
  }

  // create command word
  if (prio.Len()) resare02.Append(prio);
  resare02.Append(line);
  resare02.Append(symb);

  resare02.Append('\037');

  char *r = (char *)malloc(resare02.Len() + 1);
  strcpy(r, resare02.mb_str());

  delete restrnstr;
  delete catreastr;

  return r;
}

static void *_RESCSP01(void *param)
// Remarks: See procedure RESTRN01
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  wxString rescsp01;
  //    char *rescsp01         = NULL;
  wxString *restrnstr = GetStringAttrWXS(obj, "RESTRN");
  //    GString *restrnstr        = S57_getAttVal(geo, "RESTRN");
  char restrn[LISTSIZE] = {'\0'};  // restriction list
  wxString symb;
  char *r = NULL;

  if (restrnstr->Len()) {
    _parseList(restrnstr->mb_str(), restrn, sizeof(restrn));

    if (strpbrk(restrn, "\007\010\016")) {
      // continuation A
      if (strpbrk(restrn, "\001\002\003\004\005\006"))
        symb = _T(";SY(ENTRES61)");
      else {
        if (strpbrk(restrn, "\011\012\013\014\015"))
          symb = _T(";SY(ENTRES71)");
        else
          symb = _T(";SY(ENTRES51)");
      }
    } else {
      if (strpbrk(restrn, "\001\002")) {
        // continuation B
        if (strpbrk(restrn, "\003\004\005\006"))
          symb = _T(";SY(ACHRES61)");
        else {
          if (strpbrk(restrn, "\011\012\013\014\015"))
            symb = _T( ";SY(ACHRES71)");
          else
            symb = _T(";SY(ACHRES51)");
        }

      } else {
        if (strpbrk(restrn, "\003\004\005\006")) {
          // continuation C
          if (strpbrk(restrn, "\011\012\013\014\015"))
            symb = _T(";SY(FSHRES71)");
          else
            symb = _T(";SY(FSHRES51)");

        } else {
          if (strpbrk(restrn, "\011\012\013\014\015"))
            symb = _T(";SY(INFARE51)");
          else
            symb = _T(";SY(RSRDEF51)");
        }
      }
    }

    rescsp01.Append(symb);
    rescsp01.Append('\037');

    r = (char *)malloc(rescsp01.Len() + 1);
    strcpy(r, rescsp01.mb_str());

    delete restrnstr;
  }

  return r;
}

static void *RESTRN01(void *param)
// Remarks: Objects subject to RESTRN01 are actually symbolised in sub-process
// RESCSP01, since the latter can also be accessed from other conditional
// symbology procedures. RESTRN01 merely acts as a "signpost" for
// RESCSP01.
//
// Object class RESARE is symbolised for the effect of attribute RESTRN in a
// separate conditional symbology procedure called RESARE02.
//
// Since many of the areas concerned cover shipping channels, the number of
// symbols used is minimised to reduce clutter. To do this, values of RESTRN are
// ranked for significance as follows: "Traffic Restriction" values of RESTRN:
// (1) RESTRN 7,8: entry prohibited or restricted
//     RESTRN 14: IMO designated "area to be avoided" part of a TSS
// (2) RESTRN 1,2: anchoring prohibited or restricted
// (3) RESTRN 3,4,5,6: fishing or trawling prohibited or restricted
// (4) "Other Restriction" values of RESTRN are:
//     RESTRN 9, 10: dredging prohibited or restricted,
//     RESTRN 11,12: diving prohibited or restricted,
//     RESTRN 13   : no wake area.
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  wxString *restrnstr = GetStringAttrWXS(obj, "RESTRN");

  //    GString *restrn01str = S57_getAttVal(geo, "RESTRN");
  char *restrn01 = NULL;

  if (NULL != restrnstr)
    restrn01 = (char *)_RESCSP01(param);
  else
    restrn01 = NULL;

  delete restrnstr;
  return restrn01;
}
