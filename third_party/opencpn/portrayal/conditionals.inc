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

#define UNKNOWN 1e6  // HUGE_VAL   // INFINITY/NAN

#ifndef chk_snprintf
#define chk_snprintf(buf, len, fmt, ...)                      \
  {                                                           \
    int r = snprintf(buf, len, fmt, ##__VA_ARGS__);           \
    if (r == -1 || r >= len) wxLogWarning("snprint overrun"); \
  }
#endif


#define LISTSIZE 32  // list size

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

static double _DEPVAL01(S57Obj *obj, double least_depth)
// Remarks: S-57 Appendix B1 Annex A requires in Section 6 that areas of rocks
// be encoded as area obstruction, and that area OBSTRNs and area WRECKS be
// covered by either group 1 object DEPARE or group 1 object UNSARE. If the
// value of the attribute VALSOU for an area OBSTRN or WRECKS is missing, the
// DRVAL1 of an underlying DEPARE is the preferred default for establishing a
// depth value. This procedure either finds the shallowest DRVAL1 of the one or
// more underlying DEPAREs, or returns an "unknown"" depth value to the main
// procedure for the next default procedure.

// NOTE: UNSARE test is useless since least_depth is already UNKNOWN
{
  least_depth = UNKNOWN;

  /*
      S57_geo *geoTmp = geo;

      // NOTE: the geo list is unchange (_UDWHAZ03 will unlink geo)
      while (NULL != (geoTmp = S57_nextObj(geoTmp))) {
          GString *objlstr = S57_getAttVal(geoTmp, "OBJL");
          int      objl    = (NULL == objlstr) ? 0 : atoi(objlstr->str);

          // get area DEPARE  that intersect this area
          if (DEPARE==objl && LINES_T==S57_getObjtype(geo)) {
              GString *drval1str = S57_getAttVal(geoTmp, "DRVAL1");
              double   drval1    = (NULL == drval1str) ? 9.0 :
     atof(drval1str->str);

              if (NULL != drval1str) {
                  if (UNKNOWN==least_depth || least_depth<drval1)
                      least_depth = drval1;
              }

          }
      }
    */
  return least_depth;
}

wxString *_UDWHAZ03(S57Obj *obj, double depth_value,
                           ObjRazRules *rzRules, bool *promote_return)
// Remarks: Obstructions or isolated underwater dangers of depths less than the
// safety contour which lie within the safe waters defined by the safety contour
// are to be presented by a specific isolated danger symbol as hazardous objects
// and put in IMO category DISPLAYBASE (see (3), App.2, 1.3). This task
// is performed by this conditional symbology procedure.
{
  wxString udwhaz03str;
  int danger = FALSE;
  int expsou = 0;
  double safety_contour = S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR);
  bool b_promote = false;

  if (depth_value == UNKNOWN) {
    GetIntAttr(obj, "EXPSOU", expsou);
    if (expsou != 1) danger = TRUE;
  }
  if (danger == FALSE && (expsou == 1 || depth_value <= safety_contour)) {
    // that intersect this point/line/area for OBSTRN04
    // that intersect this point/area      for WRECKS02

    // get area DEPARE & DRGARE that intersect this point/line/area

    std::list<S57Obj*> *pobj_list = NULL;
     if (obj->m_chart_context->chart){
      chart_context *pcc = obj->m_chart_context;
      s57chart *chart = (s57chart*)obj->m_chart_context->chart;
      pobj_list = (chart->*pcc->pt2GetAssociatedObjects)(obj);
     }
    else{
      danger = false;
    }

    if (pobj_list) {
      for (S57Obj* ptest_obj: *pobj_list) {
        if (GEO_LINE == ptest_obj->Primitive_type) {
          double drval2 = 0.0;
          GetDoubleAttr(ptest_obj, "DRVAL2", drval2);

          if (drval2 < safety_contour) {
            danger = TRUE;
            break;
          }
        } else {
          double drval1 = 0.0;
          GetDoubleAttr(ptest_obj, "DRVAL1", drval1);

#if 0
                    double drval2 = 0.0;
                    GetDoubleAttr(ptest_obj, "DRVAL2", drval2);

                    if(expsou == 1 || depth_value < drval2 )
                        b_promote = true;
#endif

          if (drval1 >= safety_contour && expsou != 1) {
            danger = TRUE;
            break;
          }
        }
      }

      delete pobj_list;
    }
  }

  if (TRUE == danger) {
    int watlev = 0;  // Enum 0 invalid
    GetIntAttr(obj, "WATLEV", watlev);

    if ((1 == watlev) || (2 == watlev)) {
      // dry
    } else {
      udwhaz03str = _T(";SY(ISODGR51)");  //_T(";OP(8OD14010);SY(ISODGR51)");
      //                  S57_setAtt(geo, "SCAMIN", "INFINITE");
    }

    //  Move this object to DisplayBase category
    rzRules->obj->m_DisplayCat = DISPLAYBASE;

   }

  if (promote_return) *promote_return = b_promote;

  wxString *ret_str = new wxString(udwhaz03str);
  return ret_str;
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

wxString SNDFRM02(S57Obj *obj, double depth_value_in)
// Remarks: Soundings differ from plain text because they have to be readable
// under all circumstances and their digits are placed according to special
// rules. This conditional symbology procedure accesses a set of carefully
// designed sounding symbols provided by the symbol library and composes them to
// sounding labels. It symbolizes swept depth and it also symbolizes for low
// reliability as indicated by attributes QUASOU and QUAPOS.
{
  wxString sndfrm02;
  char temp_str[LISTSIZE] = {'\0'};
  wxString symbol_prefix;

  char symbol_prefix_a[200];

  wxString *tecsoustr = GetStringAttrWXS(obj, "TECSOU");
  char tecsou[LISTSIZE] = {'\0'};

  wxString *quasoustr = GetStringAttrWXS(obj, "QUASOU");
  char quasou[LISTSIZE] = {'\0'};

  wxString *statusstr = GetStringAttrWXS(obj, "STATUS");
  char status[LISTSIZE] = {'\0'};

  double leading_digit = 0.0;

  double safety_depth = S52_getMarinerParam(S52_MAR_SAFETY_DEPTH);

  //      Do the math to convert soundings to ft/metres/fathoms on request
  double depth_value = depth_value_in;

  //      If the sounding value from the ENC (or SENC) is bogus, so state
  if (depth_value_in > 40000.) depth_value = 99999.;
  if (depth_value_in < -1000.) depth_value = 0.;

  switch (ps52plib->m_nDepthUnitDisplay) {
    case 0:
      depth_value = depth_value * (1.0 / 0.3048);  // feet
      safety_depth = safety_depth * (1.0 / 0.3048);
      break;
    case 2:
      depth_value = depth_value * (1.0 / 0.3048) / 6;  // fathoms
      safety_depth = safety_depth * (1.0 / 0.3048) / 6;
      break;
    default:
      break;
  }

  // FIXME: test to fix the rounding error (!?)
  depth_value += (depth_value > 0.0) ? 0.01 : -0.01;
  leading_digit = (int)fabs(depth_value);

  if (depth_value <= safety_depth)  // S52_getMarinerParam(S52_MAR_SAFETY_DEPTH)
    symbol_prefix = _T("SOUNDS");
  else
    symbol_prefix = _T("SOUNDG");

  strcpy(symbol_prefix_a, symbol_prefix.mb_str());

  if (NULL != tecsoustr) {
    _parseList(tecsoustr->mb_str(), tecsou, sizeof(tecsou));
    if (strpbrk(tecsou, "\006")) {
      chk_snprintf(temp_str, LISTSIZE, ";SY(%sB1)", symbol_prefix_a);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    }
  }

  if (NULL != quasoustr)
    _parseList(quasoustr->mb_str(), quasou, sizeof(quasou));
  if (NULL != statusstr)
    _parseList(statusstr->mb_str(), status, sizeof(status));

  if (strpbrk(quasou, "\003\004\005\010\011") || strpbrk(status, "\022")) {
    chk_snprintf(temp_str, LISTSIZE, ";SY(%sC2)", symbol_prefix_a);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
  } else {
    int quapos = 0;
    GetIntAttr(obj, "QUAPOS", quapos);
    if (0 != quapos) {
      if (2 <= quapos && quapos < 10) {
        chk_snprintf(temp_str, LISTSIZE, ";SY(%sC2)", symbol_prefix_a);
        sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      }
    }
  }

  // Continuation A
  if (fabs(depth_value) < 10.0) {
    //      If showing as "feet", round off to one digit only
    if ((ps52plib->m_nDepthUnitDisplay == 0) && (depth_value > 0)) {
      double r1 = depth_value;
      depth_value = wxRound(r1);
      leading_digit = (int)depth_value;
    }

    if (depth_value < 10.0) {
      // can be above water (negative)
      int fraction = (int)abs((fabs(depth_value) - leading_digit) * 10);

      chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                   (int)abs(leading_digit));
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      if (fraction > 0) {
        chk_snprintf(temp_str, LISTSIZE, ";SY(%s5%1i)", symbol_prefix_a,
                     fraction);
        sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      }

      // above sea level (negative)
      if (depth_value < 0.0) {
        chk_snprintf(temp_str, LISTSIZE, ";SY(%sA1)", symbol_prefix_a);
        sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      }
      goto return_point;
    }
  }

  if (fabs(depth_value) < 31.0) {
    bool b_2digit = false;
    double depth_value_pos = fabs(depth_value);

    //      If showing as "feet", round off to two digits only
    if ((ps52plib->m_nDepthUnitDisplay == 0) && (depth_value_pos > 0)) {
      double r1 = depth_value;
      depth_value = wxRound(r1);
      leading_digit = (int)depth_value_pos;
      b_2digit = true;
    }

    double fraction = fabs(depth_value_pos - floor(leading_digit));

    if (fraction != 0.0) {
      fraction = fraction * 10;
      if (leading_digit >= 10.0) {
        chk_snprintf(temp_str, LISTSIZE, ";SY(%s2%1i)", symbol_prefix_a,
                     (int)leading_digit / 10);
        sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      }

      double first_digit = floor(leading_digit / 10);
      int secnd_digit = (int)(floor(leading_digit - (first_digit * 10)));
      chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                   secnd_digit /*(int)leading_digit*/);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));

      if (!b_2digit) {
        if ((int)fraction > 0) {
          chk_snprintf(temp_str, LISTSIZE, ";SY(%s5%1i)", symbol_prefix_a,
                       (int)fraction);
          sndfrm02.Append(wxString(temp_str, wxConvUTF8));
        }
      }

      if (depth_value < 0.0) {
        chk_snprintf(temp_str, LISTSIZE, ";SY(%sA1)", symbol_prefix_a);
        sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      }

      goto return_point;
    }
  }

  // Continuation B
  if (fabs(depth_value) < 100.0) {
    leading_digit = fabs(leading_digit);

    double first_digit = floor(leading_digit / 10);
    double secnd_digit = floor(leading_digit - (first_digit * 10));

    if (depth_value < 0.0) {
      chk_snprintf(temp_str, LISTSIZE, ";SY(%s2%1i)", symbol_prefix_a,
                   (int)first_digit);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                   (int)secnd_digit);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      chk_snprintf(temp_str, LISTSIZE, ";SY(%sA1)", symbol_prefix_a);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    } else {
      chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                   (int)first_digit);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
      chk_snprintf(temp_str, LISTSIZE, ";SY(%s0%1i)", symbol_prefix_a,
                   (int)secnd_digit);
      sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    }
    goto return_point;
  }

  if (depth_value < 1000.0) {
    double first_digit = floor(leading_digit / 100);
    double secnd_digit = floor((leading_digit - (first_digit * 100)) / 10);
    double third_digit =
        floor(leading_digit - (first_digit * 100) - (secnd_digit * 10));

    chk_snprintf(temp_str, LISTSIZE, ";SY(%s2%1i)", symbol_prefix_a,
                 (int)first_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                 (int)secnd_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s0%1i)", symbol_prefix_a,
                 (int)third_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));

    goto return_point;
  }

  if (depth_value < 10000.0) {
    double first_digit = floor(leading_digit / 1000);
    double secnd_digit = floor((leading_digit - (first_digit * 1000)) / 100);
    double third_digit = floor(
        (leading_digit - (first_digit * 1000) - (secnd_digit * 100)) / 10);
    double last_digit = floor(leading_digit - (first_digit * 1000) -
                              (secnd_digit * 100) - (third_digit * 10));

    chk_snprintf(temp_str, LISTSIZE, ";SY(%s2%1i)", symbol_prefix_a,
                 (int)first_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                 (int)secnd_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s0%1i)", symbol_prefix_a,
                 (int)third_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s4%1i)", symbol_prefix_a,
                 (int)last_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));

    goto return_point;
  }

  // Continuation C
  {
    double first_digit = floor(leading_digit / 10000);
    double secnd_digit = floor((leading_digit - (first_digit * 10000)) / 1000);
    double third_digit = floor(
        (leading_digit - (first_digit * 10000) - (secnd_digit * 1000)) / 100);
    double fourth_digit = floor((leading_digit - (first_digit * 10000) -
                                 (secnd_digit * 1000) - (third_digit * 100)) /
                                10);
    double last_digit =
        floor(leading_digit - (first_digit * 10000) - (secnd_digit * 1000) -
              (third_digit * 100) - (fourth_digit * 10));

    chk_snprintf(temp_str, LISTSIZE, ";SY(%s3%1i)", symbol_prefix_a,
                 (int)first_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s2%1i)", symbol_prefix_a,
                 (int)secnd_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s1%1i)", symbol_prefix_a,
                 (int)third_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s0%1i)", symbol_prefix_a,
                 (int)fourth_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));
    chk_snprintf(temp_str, LISTSIZE, ";SY(%s4%1i)", symbol_prefix_a,
                 (int)last_digit);
    sndfrm02.Append(wxString(temp_str, wxConvUTF8));

    goto return_point;
  }

return_point:
  sndfrm02.Append('\037');

  delete tecsoustr;
  delete quasoustr;
  delete statusstr;

  return sndfrm02;
}

void *OBSTRN04(void *param)
// Remarks: Obstructions or isolated underwater dangers of depths less than the
// safety contour which lie within the safe waters defined by the safety contour
// are to be presented by a specific isolated danger symbol and put in IMO
// category DISPLAYBASE (see (3), App.2, 1.3). This task is performed
// by the sub-procedure "UDWHAZ03" which is called by this symbology
// procedure. Objects of the class "under water rock" are handled by this
// routine as well to ensure a consistent symbolization of isolated dangers on
// the seabed.
{
  wxString obstrn04str;
  //      GString *sndfrm02str = NULL;
  wxString *udwhaz03str = NULL;
  //      GString *valsoustr   = S57_getAttVal(geo, "VALSOU");
  bool b_promote = false;

  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  // TODO    Debug Hook
  //       if(obj->Index == 534)
  //             int yyp = 5;

  double valsou = UNKNOWN;
  double depth_value = UNKNOWN;
  double least_depth = UNKNOWN;

  wxString sndfrm02str;
  wxString *quapnt01str = NULL;

  GetDoubleAttr(obj, "VALSOU", valsou);
  wxString *objName = GetStringAttrWXS(obj, "OBJNAM");

  if (valsou != UNKNOWN) {
    depth_value = valsou;
    sndfrm02str = SNDFRM02(obj, valsou);
  } else {
    if (GEO_AREA == obj->Primitive_type)
      least_depth = _DEPVAL01(obj, least_depth);

    if (UNKNOWN == least_depth) {
      int catobs = 0;
      GetIntAttr(obj, "CATOBS", catobs);
      int watlev = 0;
      GetIntAttr(obj, "WATLEV", watlev);
      int expsou = 0;
      GetIntAttr(obj, "EXPSOU", expsou);
      if (expsou != 1) {
        if (6 == catobs)
          depth_value = 0.01;
        else if (0 == watlev)  // default
          depth_value = -15.0;
        else {
          switch (watlev) {
            case 5:
              depth_value = 0.0;
              break;
            case 3:
              depth_value = 0.01;
              break;
            case 4:
            case 1:
            case 2:
            default:
              depth_value = -15.0;
              break;
          }
        }
      }
    } else
      depth_value = least_depth;
  }

  udwhaz03str = _UDWHAZ03(obj, depth_value, rzRules, &b_promote);

  if (GEO_POINT == obj->Primitive_type) {
    // Continuation A
    int sounding = FALSE;
    quapnt01str = CSQUAPNT01(obj);

    if (0 != udwhaz03str->Len()) {
      obstrn04str.Append(*udwhaz03str);
      obstrn04str.Append(*quapnt01str);

      goto end;
    }

    if (UNKNOWN != valsou) {
      if (valsou <= 20.0) {
        int watlev = -9;
        GetIntAttr(obj, "WATLEV", watlev);

        if (!strncmp(obj->FeatureName, "UWTROC", 6)) {
          if (-9 == watlev) {  // default
            obstrn04str.Append(_T(";SY(DANGER51)"));
            sounding = TRUE;
          } else {
            switch (watlev) {
              case 3:
                obstrn04str.Append(_T(";SY(DANGER51)"));
                sounding = TRUE;
                break;
              case 4:
              case 5:
                obstrn04str.Append(_T(";SY(UWTROC04)"));
                sounding = FALSE;
                break;
              default:
                obstrn04str.Append(_T(";SY(DANGER51)"));
                sounding = TRUE;
                break;
            }
          }
          if (b_promote) {
            //  Move this UWTROC object to DisplayBase category
            rzRules->obj->m_DisplayCat = DISPLAYBASE;
          }
        } else {               // OBSTRN
          if (-9 == watlev) {  // default
            obstrn04str.Append(_T(";SY(DANGER01)"));
            sounding = TRUE;
          } else {
            switch (watlev) {
              case 1:
              case 2:
                obstrn04str.Append(_T(";SY(LNDARE01)"));
                sounding = FALSE;
                break;
              case 3:
                obstrn04str.Append(_T(";SY(DANGER52)"));
                sounding = TRUE;
                break;
              case 4:
              case 5:
                obstrn04str.Append(_T(";SY(DANGER53)"));
                sounding = TRUE;
                break;
              default:
                obstrn04str.Append(_T(";SY(DANGER51)"));
                sounding = TRUE;
                break;
            }
          }
        }
      } else {  // valsou > 20.0
        obstrn04str.Append(_T(";SY(DANGER52)"));
        sounding = TRUE;
      }
    } else {  // NO valsou
      //                  GString *objlstr   = S57_getAttVal(geo, "OBJL");
      //                  int     objl       = (NULL == objlstr)? 0 :
      //                  atoi(objlstr->str);
      int watlev = -9;
      GetIntAttr(obj, "WATLEV", watlev);
      //                  GString *watlevstr = S57_getAttVal(geo, "WATLEV");

      if (!strncmp(obj->FeatureName, "UWTROC", 6)) {
        if (watlev == -9)  // default
          obstrn04str.Append(_T(";SY(UWTROC04)"));
        else {
          switch (watlev) {
            case 2:
              obstrn04str.Append(_T(";SY(LNDARE01)"));
              break;
            case 3:
              obstrn04str.Append(_T(";SY(UWTROC03)"));
              break;
            default:
              obstrn04str.Append(_T(";SY(UWTROC04)"));
              break;
          }
        }

        if (b_promote) {
          //  Move this UWTROC object to DisplayBase category
          rzRules->obj->m_DisplayCat = DISPLAYBASE;
        }
      } else {             // OBSTRN
        if (-9 == watlev)  // default
          obstrn04str = _T(";SY(OBSTRN01)");
        else {
          switch (watlev) {
            case 1:
              obstrn04str.Append(_T(";SY(OBSTRN11)"));
              break;
            case 2:
              obstrn04str.Append(_T(";SY(OBSTRN11)"));
              break;
            case 3:
              obstrn04str.Append(_T(";SY(OBSTRN01)"));
              break;
            case 4:
              obstrn04str.Append(_T(";SY(OBSTRN03)"));
              break;
            case 5:
              obstrn04str.Append(_T(";SY(OBSTRN03)"));
              break;
            default:
              obstrn04str.Append(_T(";SY(OBSTRN01)"));
              break;
          }
        }
      }
    }

    if (sounding) obstrn04str.Append(sndfrm02str);

    obstrn04str.Append(*quapnt01str);

    goto end;

  }  // if geopoint
  else {
    if (GEO_LINE == obj->Primitive_type) {
      // Continuation B

      quapnt01str = CSQUAPNT01(obj);

      if (quapnt01str->Len() > 1) {
        long quapos = 0;
        quapnt01str->ToLong(&quapos);
        if (2 <= quapos && quapos < 10) {
          if (udwhaz03str->Len())
            obstrn04str.Append(_T(";LC(LOWACC41)"));
          else
            obstrn04str.Append(_T(";LC(LOWACC31)"));
        }
        goto end;
      }

      if (udwhaz03str->Len()) {
        obstrn04str.Append(_T("LS(DOTT,2,CHBLK)"));
        goto end;
      }

      if (UNKNOWN != valsou) {
        if (valsou <= 20.0)
          obstrn04str.Append(_T(";LS(DOTT,2,CHBLK)"));
        else
          obstrn04str.Append(_T(";LS(DASH,2,CHBLK)"));
      } else
        obstrn04str.Append(_T(";LS(DOTT,2,CHBLK)"));

      if (udwhaz03str->Len()) {
        //  Show the isolated danger symbol at the midpoint of the line
      } else {
        if (UNKNOWN != valsou)
          if (valsou <= 20.0) obstrn04str.Append(sndfrm02str);
      }
    }

    else  // Area feature
    {
      quapnt01str = CSQUAPNT01(obj);

      if (0 != udwhaz03str->Len()) {
        obstrn04str.Append(_T(";AC(DEPVS);AP(FOULAR01)"));
        obstrn04str.Append(_T(";LS(DOTT,2,CHBLK)"));
        obstrn04str.Append(*udwhaz03str);
        obstrn04str.Append(*quapnt01str);

        goto end;
      }

      if (UNKNOWN != valsou) {
        // BUG in CA49995B.000 if we get here because there is no color
        // beside NODATA (ie there is a hole in group 1 area!)
        // g_string_append(obstrn04, ";AC(UINFR)");

        if (valsou <= 20.0)
          obstrn04str.Append(_T(";LS(DOTT,2,CHBLK)"));
        else
          obstrn04str.Append(_T(";LS(DASH,2,CHBLK)"));

        obstrn04str.Append(sndfrm02str);

      } else {
        int watlev = -9;
        GetIntAttr(obj, "WATLEV", watlev);
        //                        GString *watlevstr = S57_getAttVal(geo,
        //                        "WATLEV");

        if (watlev == -9)  // default
          obstrn04str.Append(_T(";AC(DEPVS);LS(DOTT,2,CHBLK)"));
        else {
          switch (watlev) {
            case 1:
            case 2:
              obstrn04str.Append(_T(";AC(CHBRN);LS(SOLD,2,CSTLN)"));
              break;
            case 4:
              obstrn04str.Append(_T(";AC(DEPIT);LS(DASH,2,CSTLN)"));
              break;
            case 5:
            case 3: {
              int catobs = -9;
              GetIntAttr(obj, "CATOBS", catobs);
              if (6 == catobs)
                obstrn04str.Append(
                    _T(";AC(DEPVS);AP(FOULAR01);LS(DOTT,2,CHBLK)"));
              else
                obstrn04str.Append(_T(";AC(DEPVS);LS(DOTT,2,CHBLK)"));
            } break;
            default:
              obstrn04str.Append(_T(";AC(DEPVS);LS(DOTT,2,CHBLK)"));
              break;
          }
        }
      }
      obstrn04str.Append(*quapnt01str);
      goto end;

      /*
                  // Continuation C (AREAS_T)
                        GString *quapnt01str = CSQUAPNT01(geo);
                        if (NULL != udwhaz03str) {
                              g_string_append(obstrn04str,
         ";AC(DEPVS);AP(FOULAR01)"); g_string_append(obstrn04str,
         ";LS(DOTT,2,CHBLK)"); g_string_append(obstrn04str, udwhaz03str->str);
                              if (NULL != quapnt01str)
                                    g_string_append(obstrn04str,
         quapnt01str->str);

                              return obstrn04str;
                        }

                        if (UNKNOWN != valsou) {
                      // BUG in CA49995B.000 if we get here because there is no
         color
                      // beside NODATA (ie there is a hole in group 1 area!)
                      //g_string_append(obstrn04, ";AC(UINFR)");

                              if (valsou <= 20.0)
                                    g_string_append(obstrn04str,
         ";LS(DOTT,2,CHBLK)"); else g_string_append(obstrn04str,
         ";LS(DASH,2,CHBLK)");

                              g_string_append(obstrn04str, sndfrm02str->str);

                        } else {
                              GString *watlevstr = S57_getAttVal(geo, "WATLEV");

                              if (NULL == watlevstr)   // default
                                    g_string_append(obstrn04str,
         ";AC(DEPVS);LS(DOTT,2,CHBLK)"); else { if ('3' == *watlevstr->str) {
                                          GString *catobsstr =
         S57_getAttVal(geo, "CATOBS"); if (NULL != catobsstr && '6' ==
         *catobsstr->str) g_string_append(obstrn04str,
         ";AC(DEPVS);AP(FOULAR01);LS(DOTT,2,CHBLK)"); } else { switch
         (*watlevstr->str) { case '1': case '2': g_string_append(obstrn04str,
         ";AC(CHBRN);LS(SOLD,2,CSTLN)"); break; case '4':
         g_string_append(obstrn04str, ";AC(DEPIT);LS(DASH,2,CSTLN)"); break;
                                                case '5':
                                                case '3':
                                                      default :
         g_string_append(obstrn04str, ";AC(DEPVS);LS(DOTT,2,CHBLK)");  break;
                                          }
                                    }
                              }
                        }

                        g_string_append(obstrn04str, quapnt01str->str);

                        return obstrn04str;
      */
    }  // area
  }

end:

  // This is a specialization, to print OBJNAM for obstructions, if available
  // Seen in NZ ENCs, e.g. "Horn Rock"
  if (objName) {
    obstrn04str.Append(_T(";TX(OBJNAM,1,2,3,'15118',-1,-1,CHBLK,26)"));
    delete objName;
  }

  obstrn04str.Append('\037');

  char *r = (char *)malloc(obstrn04str.Len() + 1);
  strcpy(r, obstrn04str.mb_str());

  delete udwhaz03str;
  delete quapnt01str;

  return r;
}

void *WRECKS02(void *param)
// Remarks: Wrecks of depths less than the safety contour which lie within the
// safe waters defined by the safety contour are to be presented by a specific
// isolated danger symbol and put in IMO category DISPLAYBASE (see (3), App.2,
// 1.3). This task is performed by the sub-procedure "UDWHAZ03" which is
// called by this symbology procedure.
{
  wxString wrecks02str;
  wxString sndfrm02str;
  wxString *udwhaz03str = NULL;
  wxString *quapnt01str = NULL;
  double least_depth = UNKNOWN;
  double depth_value = UNKNOWN;
  //    GString *valsoustr   = S57_getAttVal(geo, "VALSOU");
  double valsou = UNKNOWN;
  bool b_promote = false;

  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  GetDoubleAttr(obj, "VALSOU", valsou);

  int watlev = -9;
  GetIntAttr(obj, "WATLEV", watlev);
  int catwrk = -9;
  GetIntAttr(obj, "CATWRK", catwrk);

  int quasou = -9;
  // QUASOU is a list ie a string for us
  wxString *quasoustr = GetStringAttrWXS(obj, "QUASOU");
  char quasouchar[LISTSIZE] = {'\0'};

  double safety_contour = S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR);

  if (UNKNOWN != valsou) {
    depth_value = valsou;
    sndfrm02str = SNDFRM02(obj, depth_value);
  } else {
    if (GEO_AREA == obj->Primitive_type)
      least_depth = _DEPVAL01(obj, least_depth);

    if (least_depth == UNKNOWN)
    /*
            {
                // WARNING: ambiguity removed in WRECKS03 (see update)

                if (-9 == watlev) // default
                    depth_value = -15.0;
                else
                    switch (watlev)
                      { // ambiguous
                        case 1:
                        case 2: depth_value = -15.0 ; break;
                        case 3: depth_value =   0.01; break;
                        case 4: depth_value = -15.0 ; break;
                        case 5: depth_value =   0.0 ; break;
                        case 6: depth_value = -15.0 ; break;
                        default :
                              {
                                  if (-9 != catwrk)
                                  {
                                        switch (catwrk)
                                        {
                                              case 1: depth_value =  20.0;
       break; case 2: depth_value =   0.0; break; case 4: case 5: depth_value =
       -15.0; break;
                                        }
                                   }
                              }
                      }
            }
    */
    ////////////////////////////////////////////////
    //    DSR New Logic Here  (FIXME)
    {
      if (-9 != catwrk) {
        switch (catwrk) {
          case 1:
            depth_value = 20.0;
            break;  // safe
          case 2:
            depth_value = 0.0;
            break;  // dangerous
          case 4:
          case 5:
            depth_value = -15.0;
            break;
        }
      } else {
        if (-9 == watlev)  // default
          depth_value = -15.0;
        else
          switch (watlev) {
            case 1:
            case 2:
              depth_value = -15.0;
              break;
            case 3:
              depth_value = 0.01;
              break;
            case 4:
              depth_value = -15.0;
              break;
            case 5:
              depth_value = 0.0;
              break;
            case 6:
              depth_value = -15.0;
              break;
          }
      }

    }

    else
      depth_value = least_depth;
  }
  if (NULL != quasoustr)
    _parseList(quasoustr->mb_str(), quasouchar, sizeof(quasouchar));

  if (quasouchar[0] == 0 || NULL == strpbrk(quasouchar, "\07")) {
    // Fixes FS 165   XXX where it is?
    // 7 is 'least depth unknown, safe clearance at value shown'
    udwhaz03str = _UDWHAZ03(obj, depth_value, rzRules, &b_promote);

  } else {
    quasou = 7;
    udwhaz03str = new wxString();
  }
  quapnt01str = CSQUAPNT01(obj);

  if (GEO_POINT == obj->Primitive_type) {
    if (0 != udwhaz03str->Len()) {
      wrecks02str = wxString(*udwhaz03str);

      wrecks02str.Append(*quapnt01str);

    } else {
      // Continuation A (POINT_T)
      if (UNKNOWN != valsou) {
        ///////////////////////////////////////////
        //    DSR New logic here, FIXME check s52 specs

        /*
                        if (valsou <= 20.0)
                        {
                            wrecks02str = wxString(";SY(DANGER51)");
                            if (NULL != sndfrm02str)
                                wrecks02str.Append(sndfrm02str);
                        }
                        else
                            wrecks02str = wxString(";SY(DANGER52)");
        */
        if ((valsou <
             safety_contour) /* || (2 == catwrk)*/)  // maybe redundant, seems
                                                     // like wrecks with valsou
                                                     // < 20 are always coded as
                                                     // "dangerous wrecks"
                                                     // Excluding (2 == catwrk)
                                                     // matches Caris logic
          wrecks02str = wxString(_T(";SY(DANGER51)"));
        else
          wrecks02str = wxString(_T(";SY(DANGER52)"));
        wrecks02str.Append(_T(";TX('Wk',3,1,2,'15110',2,0,CHBLK,21)"));
        if (7 == quasou)  // Fixes FS 165
          wrecks02str.Append(_T(";SY(WRECKS07)"));

        wrecks02str.Append(sndfrm02str);  // always show valsou depth
        ///////////////////////////////////////////

        wrecks02str.Append(*udwhaz03str);
        wrecks02str.Append(*quapnt01str);

      } else {
        wxString sym;

        if (-9 != catwrk && -9 != watlev) {
          if (1 == catwrk && 3 == watlev)
            sym = _T(";SY(WRECKS04)");
          else {
            if (2 == catwrk && 3 == watlev)
              sym = _T(";SY(WRECKS05)");
            else {
              if (4 == catwrk || 5 == catwrk)
                sym = _T(";SY(WRECKS01)");
              else {
                if (1 == watlev || 2 == watlev || 5 == watlev || 4 == watlev) {
                  sym = _T(";SY(WRECKS01)");
                } else
                  sym = _T(";SY(WRECKS05)");  // default
              }
            }
          }
        }

        wrecks02str = sym;
        if (NULL != quapnt01str) wrecks02str.Append(*quapnt01str);
      }
    }

  } else {
    // Continuation B (AREAS_T)
    int quapos = 0;
    GetIntAttr(obj, "QUAPOS", quapos);

    wxString line;

    if (2 <= quapos && quapos < 10)
      line = _T(";LC(LOWACC41)");
    else {
      if (0 != udwhaz03str->Len())
        line = _T(";LS(DOTT,2,CHBLK)");
      else {
        if (UNKNOWN != valsou) {
          if (valsou <= 20)
            line = _T(";LS(DOTT,2,CHBLK)");
          else
            line = _T(";LS(DASH,2,CHBLK)");
        } else {
          if (-9 == watlev)
            line = _T(";LS(DOTT,2,CSTLN)");
          else {
            switch (watlev) {
              case 1:
              case 2:
                line = _T(";LS(SOLD,2,CSTLN)");
                break;
              case 4:
                line = _T(";LS(DASH,2,CSTLN)");
                break;
              case 3:
              case 5:

              default:
                line = _T(";LS(DOTT,2,CSTLN)");
                break;
            }
          }
        }
      }
    }
    wrecks02str = wxString(line);

    if (UNKNOWN != valsou) {
      if (valsou <= 20) {
        wrecks02str.Append(*udwhaz03str);
        wrecks02str.Append(*quapnt01str);
        wrecks02str.Append(sndfrm02str);

      } else {
        // NOTE: ??? same as above ???
        wrecks02str.Append(*udwhaz03str);
        wrecks02str.Append(*quapnt01str);
      }
    } else {
      wxString ac;

      if (-9 == watlev)
        ac = _T(";AC(DEPVS)");
      else
        switch (watlev) {
          case 1:
          case 2:
            ac = _T(";AC(CHBRN)");
            break;
          case 4:
            ac = _T(";AC(DEPIT)");
            break;
          case 5:
          case 3:
          default:
            ac = _T(";AC(DEPVS)");
            break;
        }

      wrecks02str.Append(ac);

      wrecks02str.Append(*udwhaz03str);
      wrecks02str.Append(*quapnt01str);
    }
  }

  wrecks02str.Append('\037');

  char *r = (char *)malloc(wrecks02str.Len() + 1);
  strcpy(r, wrecks02str.mb_str());

  delete udwhaz03str;
  delete quapnt01str;
  delete quasoustr;
  return r;
}

wxArrayPtrVoid *GetChartFloatingATONArray(ObjRazRules *rzRules) {
  S57Obj *obj = rzRules->obj;
  if (obj->m_chart_context)
    return obj->m_chart_context->pFloatingATONArray;
  else
    return NULL;
}
static int _atPtPos(S57Obj *objNew, wxArrayPtrVoid *curntList, int bSectorCheck)
// return TRUE if there is a light at this position
// or if its an extended arc radius else FALSE
{
  unsigned int i;

  if (NULL == curntList) return false;

  for (i = 0; i < curntList->GetCount(); i++) {
    S57Obj *objOld = (S57Obj *)curntList->Item(i);

    if ((objOld->x == objNew->x) && (objOld->y == objNew->y)) {
      if (!bSectorCheck) return TRUE;
      /*
                  else {
                      // check for extend arc radius
                      GString *Asectr1str = S57_getAttVal(geoOld, "SECTR1");
                      GString *Asectr2str = S57_getAttVal(geoOld, "SECTR2");
                      GString *Bsectr1str = S57_getAttVal(geoNew, "SECTR1");
                      GString *Bsectr2str = S57_getAttVal(geoNew, "SECTR2");

                      // check  present
                      if (NULL == Asectr1str ||
                          NULL == Asectr1str ||
                          NULL == Asectr1str ||
                          NULL == Asectr1str)
                          return FALSE;

                      {
                          double Asectr1 = atof(Asectr1str->str);
                          double Asectr2 = atof(Asectr2str->str);
                          double Bsectr1 = atof(Bsectr1str->str);
                          double Bsectr2 = atof(Bsectr2str->str);
                          double Asweep = (Asectr1 > Asectr2) ?
                              Asectr2-Asectr1+360 : Asectr2-Asectr1;
                          double Bsweep = (Bsectr1 > Bsectr2) ?
                              Bsectr2-Bsectr1+360 : Bsectr2-Bsectr1;

                          // check sector overlap
                          if (Asectr2<=Bsectr1 || Asectr1>=Bsectr2) {
                              if (Asweep == Bsweep) {
                                  g_string_truncate(Bsectr2str, 0);
                                  g_string_sprintf(Bsectr2str, "%f",Bsectr2-1);
                                  S57_setAtt(geoNew, "SECTR2", Bsectr2str->str);
                              }

                              return FALSE;
                          }

                          // check if other sector larger
                          if (Asweep >= Bsweep)
                              return TRUE;
                      }
                  }
      */
    }
  }

  return FALSE;
}
void *TOPMAR01(void *param)
// Remarks: Topmark objects are to be symbolized through consideration of their
// platforms e.g. a buoy. Therefore this conditional symbology procedure
// searches for platforms by looking for other objects that are located at the
// same position.. Based on the finding whether the platform is rigid or
// floating, the respective upright or sloping symbol is selected and presented
// at the objects location. Buoyf symbols and topmark symbols have been
// carefully designed to fit to each other when combined at the same position.
// The result is a composed symbol that looks like the traditional symbols the
// mariner is used to.
{
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  int top_int = 0;
  bool battr = GetIntAttr(obj, "TOPSHP", top_int);

  wxString sy;

  if (!battr)
    sy = _T(";SY(QUESMRK1)");
  else {
    int floating = FALSE;  // not a floating platform
    int topshp = (!battr) ? 0 : top_int;

    if (TRUE == _atPtPos(obj, GetChartFloatingATONArray(rzRules), false))
       floating = TRUE;

    if (floating) {
      // floating platform
      switch (topshp) {
        case 1:
          sy = _T(";SY(TOPMAR02)");
          break;
        case 2:
          sy = _T(";SY(TOPMAR04)");
          break;
        case 3:
          sy = _T(";SY(TOPMAR10)");
          break;
        case 4:
          sy = _T(";SY(TOPMAR12)");
          break;

        case 5:
          sy = _T(";SY(TOPMAR13)");
          break;
        case 6:
          sy = _T(";SY(TOPMAR14)");
          break;
        case 7:
          sy = _T(";SY(TOPMAR65)");
          break;
        case 8:
          sy = _T(";SY(TOPMAR17)");
          break;

        case 9:
          sy = _T(";SY(TOPMAR16)");
          break;
        case 10:
          sy = _T(";SY(TOPMAR08)");
          break;
        case 11:
          sy = _T(";SY(TOPMAR07)");
          break;
        case 12:
          sy = _T(";SY(TOPMAR14)");
          break;

        case 13:
          sy = _T(";SY(TOPMAR05)");
          break;
        case 14:
          sy = _T(";SY(TOPMAR06)");
          break;
        case 17:
          sy = _T(";SY(TMARDEF2)");
          break;
        case 18:
          sy = _T(";SY(TOPMAR10)");
          break;

        case 19:
          sy = _T(";SY(TOPMAR13)");
          break;
        case 20:
          sy = _T(";SY(TOPMAR14)");
          break;
        case 21:
          sy = _T(";SY(TOPMAR13)");
          break;
        case 22:
          sy = _T(";SY(TOPMAR14)");
          break;

        case 23:
          sy = _T(";SY(TOPMAR14)");
          break;
        case 24:
          sy = _T(";SY(TOPMAR02)");
          break;
        case 25:
          sy = _T(";SY(TOPMAR04)");
          break;
        case 26:
          sy = _T(";SY(TOPMAR10)");
          break;

        case 27:
          sy = _T(";SY(TOPMAR17)");
          break;
        case 28:
          sy = _T(";SY(TOPMAR18)");
          break;
        case 29:
          sy = _T(";SY(TOPMAR02)");
          break;
        case 30:
          sy = _T(";SY(TOPMAR17)");
          break;

        case 31:
          sy = _T(";SY(TOPMAR14)");
          break;
        case 32:
          sy = _T(";SY(TOPMAR10)");
          break;
        case 33:
          sy = _T(";SY(TMARDEF2)");
          break;
        default:
          sy = _T(";SY(TMARDEF2)");
          break;
      }
    } else {
      // not a floating platform
      switch (topshp) {
        case 1:
          sy = _T(";SY(TOPMAR22)");
          break;
        case 2:
          sy = _T(";SY(TOPMAR24)");
          break;
        case 3:
          sy = _T(";SY(TOPMAR30)");
          break;
        case 4:
          sy = _T(";SY(TOPMAR32)");
          break;

        case 5:
          sy = _T(";SY(TOPMAR33)");
          break;
        case 6:
          sy = _T(";SY(TOPMAR34)");
          break;
        case 7:
          sy = _T(";SY(TOPMAR85)");
          break;
        case 8:
          sy = _T(";SY(TOPMAR86)");
          break;

        case 9:
          sy = _T(";SY(TOPMAR36)");
          break;
        case 10:
          sy = _T(";SY(TOPMAR28)");
          break;
        case 11:
          sy = _T(";SY(TOPMAR27)");
          break;
        case 12:
          sy = _T(";SY(TOPMAR14)");
          break;

        case 13:
          sy = _T(";SY(TOPMAR25)");
          break;
        case 14:
          sy = _T(";SY(TOPMAR26)");
          break;
        case 15:
          sy = _T(";SY(TOPMAR88)");
          break;
        case 16:
          sy = _T(";SY(TOPMAR87)");
          break;

        case 17:
          sy = _T(";SY(TMARDEF1)");
          break;
        case 18:
          sy = _T(";SY(TOPMAR30)");
          break;
        case 19:
          sy = _T(";SY(TOPMAR33)");
          break;
        case 20:
          sy = _T(";SY(TOPMAR34)");
          break;

        case 21:
          sy = _T(";SY(TOPMAR33)");
          break;
        case 22:
          sy = _T(";SY(TOPMAR34)");
          break;
        case 23:
          sy = _T(";SY(TOPMAR34)");
          break;
        case 24:
          sy = _T(";SY(TOPMAR22)");
          break;

        case 25:
          sy = _T(";SY(TOPMAR24)");
          break;
        case 26:
          sy = _T(";SY(TOPMAR30)");
          break;
        case 27:
          sy = _T(";SY(TOPMAR86)");
          break;
        case 28:
          sy = _T(";SY(TOPMAR89)");
          break;

        case 29:
          sy = _T(";SY(TOPMAR22)");
          break;
        case 30:
          sy = _T(";SY(TOPMAR86)");
          break;
        case 31:
          sy = _T(";SY(TOPMAR14)");
          break;
        case 32:
          sy = _T(";SY(TOPMAR30)");
          break;
        case 33:
          sy = _T(";SY(TMARDEF1)");
          break;
        default:
          sy = _T(";SY(TMARDEF1)");
          break;
      }
    }
  }

  wxString topmar;
  topmar.Append(sy);
  topmar.Append('\037');

  char *r = (char *)malloc(topmar.Len() + 1);
  strcpy(r, topmar.mb_str());

  return r;
}
void *DATCVR01(void *param) {
  // Remarks: This conditional symbology procedure describes procedures for:
  // - symbolizing the limit of ENC coverage;
  // - symbolizing navigational purpose boundaries ("scale boundarie"); and
  // - indicating overscale display.
  //
  // Note that the mandatory meta object CATQUA is symbolized by the look-up
  // table.
  //
  // Because the methods adopted by an ECDIS to meet the IMO and IHO
  // requirements listed on the next page will depend on the manufacturer's
  // software, and cannot be described in terms of a flow chart in the same way
  // as other conditional procedures, this procedure is in the form of written
  // notes.

  //    ObjRazRules *rzRules = (ObjRazRules *)param;
  //    S57Obj *obj = rzRules->obj;

  wxString rule_str;
  ///////////////////////
  // 1- REQUIREMENT
  // (IMO/IHO specs. explenation)

  ///////////////////////
  // 2- ENC COVERAGE
  //
  // 2.1- Limit of ENC coverage
  // datcvr01 = g_string_new(";OP(3OD11060);LC(HODATA01)");
  rule_str.Append(_T("LC(HODATA01)"));
  //    rule_str.Append("AC(DEPDW)");
  // FIXME: get cell extend

  // 2.2- No data areas
  // This can be done outside of CS (ie when clearing the screen in Mesa)
  // FIXME: ";OP(0---);AC(NODATA)"
  // FIXME: set geo to cover earth (!)

  //////////////////////
  // 3- SCALE BOUNDARIES
  //
  // 3.1- Chart scale boundaties
  // FIXME;
  // g_string_append(datcvr01, ";LS(SOLD,1,CHGRD)");
  // -OR- LC(SCLBDYnn) (?)
  //
  // ;OP(3OS21030)

  // 3.2- Graphical index of navigational purpose
  // FIXME: draw extent of available SENC in DB

  //////////////////////
  // 4- OVERSCALE
  //
  // FIXME: get meta date CSCL of DSPM field
  // FIXME: get object M_CSCL or CSCALE
  //
  // 4.1- Overscale indication
  // FIXME: compute, scale = [denominator of the compilation scale] /
  //                         [denominator of the display scale]
  // FIXME: draw overscale indication (ie TX("X%3.1f",scale))
  //
  // 4.2- Ovescale area at a chart scale boundary
  // FIXME: test if next chart is over scale (ie going from large scale chart
  //        to a small scale chart)
  // FIXME: draw AP(OVERSC01) on overscale part of display
  // g_string(";OP(3OS21030)");

  //
  // 4.3- Larger scale data available
  // FIXME: display indication of better scale available (?)

  wxString datcvr01;
  datcvr01.Append(rule_str);
  datcvr01.Append('\037');

  char *r = (char *)malloc(datcvr01.Len() + 1);
  strcpy(r, datcvr01.mb_str());

  return r;
}
void *SYMINS01(void *param) {
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;
  char symins[81] = {'\0'};
  GetStringAttr(obj, "SYMINS", symins, 79);

  strcat(symins, "\037");
  char *r = (char *)malloc(strlen(symins) + 1);
  strcpy(r, symins);

  return r;
}
void *DEPARE01(void *param) {
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;

  double drval1, drval2 = -1.0;
  bool drval1_found;

  //      Determine the color based on mariner selections

  drval1 = -1.0;  // default values
  drval1_found = GetDoubleAttr(obj, "DRVAL1", drval1);
  // drval2 = drval1 + 0.01;
  GetDoubleAttr(obj, "DRVAL2", drval2);
  //make sure drval2 is higher then drval1, always even in bad charts
  if (drval2 <= drval1) drval2 = drval1 + 0.01;

  //   Create a string of the proper color reference

  wxString rule_str = _T("AC(DEPIT)");

  if (drval1 >= 0.0 && drval2 > 0.0) rule_str = _T("AC(DEPVS)");

  if (TRUE == S52_getMarinerParam(S52_MAR_TWO_SHADES)) {
    if (drval1 >= S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR) &&
        drval2 > S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR)) {
      rule_str = _T("AC(DEPDW)");
    }
  } else {
    if (drval1 >= S52_getMarinerParam(S52_MAR_SHALLOW_CONTOUR) &&
        drval2 > S52_getMarinerParam(S52_MAR_SHALLOW_CONTOUR))
      rule_str = _T("AC(DEPMS)");

    if (drval1 >= S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR) &&
        drval2 > S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR)) {
      rule_str = _T("AC(DEPMD)");
    }

    if (drval1 >= S52_getMarinerParam(S52_MAR_DEEP_CONTOUR) &&
        drval2 > S52_getMarinerParam(S52_MAR_DEEP_CONTOUR)) {
      rule_str = _T("AC(DEPDW)");
    }
  }

  //  If object is DRGARE....

  if (!strncmp(rzRules->LUP->OBCL, "DRGARE", 6)) {
    if (!drval1_found)  // If DRVAL1 was not defined...
    {
      rule_str = _T("AC(DEPMD)");
    }
    rule_str.Append(_T(";AP(DRGARE01)"));
    rule_str.Append(_T(";LS(DASH,1,CHGRF)"));

    // Todo Restrictions
    /*
            char pval[30];
            if(true == GetStringAttr(obj, "RESTRN", pval, 20))
            {
                GString *rescsp01 = _RESCSP01(geo);
                if (NULL != rescsp01)
                {
                    g_string_append(depare01, rescsp01->str);
                    g_string_free(rescsp01, TRUE);
                }
            }
    */
  }

  rule_str.Append('\037');

  return strdup(rule_str.mb_str());
}
void *DEPCNT02(void *param)
// Remarks: An object of the class "depth contour" or "line depth area" is
// highlighted and must be shown under all circumstances if it matches the
// safety contour depth value entered by the mariner (see IMO PS 3.6). But,
// while the mariner is free to enter any safety contour depth value that he
// thinks is suitable for the safety of his ship, the SENC only contains a
// limited choice of depth contours. This symbology procedure determines whether
// a contour matches the selected safety contour. If the selected safety contour
// does not exist in the data, the procedure will default to the next deeper
// contour. The contour selected is highlighted as the safety contour and put in
// DISPLAYBASE. The procedure also identifies any line segment of the spatial
// component of the object that has a "QUAPOS" value indicating unreliable
// positioning, and symbolizes it with a double dashed line.
//
// Note: Depth contours are not normally labeled. The ECDIS may provide labels,
// on demand only as with other text, or provide the depth value on cursor
// picking
{
  //      GString *depcnt02  = NULL;
  //      int      safe      = FALSE;     // initialy not a safety contour
  //      GString *objlstr   = NULL;
  //      int      objl      = 0;
  //      GString *quaposstr = NULL;
  //      int      quapos    = 0;
  double drval1, drval2 = -1.0;
  bool safe = FALSE;
  wxString rule_str;
  double safety_contour = S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR);

  //      objlstr = S57_getAttVal(geo, "OBJL");
  //      objl    = (NULL == objlstr) ? 0 : atoi(objlstr->str);

  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;
  // Debug
        //if(obj->Index == 5014)
              //int tty = 5;

  if ((!strncmp(obj->FeatureName, "DEPARE", 6)) &&
      GEO_LINE == obj->Primitive_type) {
    drval1 = 0.0;  // default values
    GetDoubleAttr(obj, "DRVAL1", drval1);
    drval2 = drval1;
    GetDoubleAttr(obj, "DRVAL2", drval2);

    if (drval1 <= safety_contour) {
      if (drval2 >= safety_contour) safe = TRUE;
    }

    else {
      double next_safe_contour = 1e6;
      next_safe_contour = obj->m_chart_context->safety_contour;
      if (fabs(drval1 - next_safe_contour) < 1e-4) safe = true;
    }

  } else {
    // continuation A (DEPCNT)
    double valdco = 0;
    GetDoubleAttr(obj, "VALDCO", valdco);

    if (valdco == safety_contour)
      safe = TRUE;  // this is useless !?!?

    else {
      double next_safe_contour = 1e6;
      next_safe_contour = obj->m_chart_context->safety_contour;
      if (fabs(valdco - next_safe_contour) < 1e-4) safe = true;
    }

      /*
                        if (valdco > safety_contour)
                        {
                              safe = FALSE;
                              if (1 == S52_state)
                                    return NULL;
                              else {
                                    S57_geo *geoTmp = geo;

                          // get area DEPARE & DRGARE that intersect this line
                                    while (NULL != (geoTmp =
         S57_nextObj(geoTmp))){ GString *drval1str = S57_getAttVal(geoTmp,
         "DRVAL1"); double   drval1    = (NULL == drval1str) ? 0.0 :
         atof(drval1str->str);

                                          if (NULL == drval1str) {
                                                safe = TRUE;
                                                break;
                                          }

                                          if (drval1 <
         S52_getMarinerParam(S52_MAR_SAFETY_CONTOUR)) { safe = TRUE; break;
                                          }
                                    }
                          // debug trace
                          //if (safe) PRINTF("** DEPCN: SAFE FOUND**\n");
                              }

      */
  }

  // Continuation B
  int quapos = 0;
  GetIntAttr(obj, "QUAPOS",
             quapos);  // QUAPOS is an E (Enumerated) type attribute

  if (0 != quapos) {
    if (2 <= quapos && quapos < 10) {
      if (safe) {
        wxString safeCntr = _T("LS(DASH,2,DEPSC)");
        S57Obj tempObj;
        LUPrec *safelup = ps52plib->S52_LUPLookup(PLAIN_BOUNDARIES, "SAFECD",
                                                  &tempObj, false);
        if (safelup) safeCntr = safelup->INST;
        rule_str = _T(";") + safeCntr;
      } else
        rule_str = _T(";LS(DASH,1,DEPCN)");
    }
  } else {
    if (safe) {
      wxString safeCntr = _T("LS(SOLD,2,DEPSC)");
      S57Obj tempObj;
      LUPrec *safelup =
          ps52plib->S52_LUPLookup(PLAIN_BOUNDARIES, "SAFECN", &tempObj, false);
      if (safelup) safeCntr = safelup->INST;
      rule_str = _T(";") + safeCntr;
    } else
      rule_str = _T(";LS(SOLD,1,DEPCN)");
  }

  if (safe) {
    //            S57_setAtt(geo, "SCAMIN", "INFINITE");
    //            rule_str.Prepend(_T(";OP(8OD13010)"));       //depcnt02 =
    //            g_string_prepend(depcnt02, ";OP(8OD13010)");
    //  Move this object to DisplayBase category
    rzRules->obj->m_DisplayCat = DISPLAYBASE;
    rzRules->obj->Scamin = 1e8+1;  // effectively no SCAMIN
    //            rzRules->LUP->DPRI = PRIO_HAZARDS;

  } else {
    //            rule_str.Prepend(_T(";OP(---33020)"));       //depcnt02 =
    //            g_string_prepend(depcnt02, ";OP(---33020)");
  }
  // facultative in S-52
  // if (TRUE == S52_getMarinerParam(S52_MAR_SHOW_TEXT)) {
  //    GString *sndfrm02 = _SNDFRM02(geo, depth_value);
  //    depcnt02 = g_string_append(depcnt02, sndfrm02->str);
  //    g_string_free(sndfrm02, TRUE);
  //}

  // debug
  // PRINTF("depth= %f\n", depth_value);

  //           S57_unlinkObj(geo);

  rule_str.Append('\037');

  return strdup(rule_str.mb_str());

  //            return depcnt02;
}
