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

#define UNKNOWN 1e6
#define LISTSIZE 32
static int _parseList(const char *str_in, char *buf, int buf_size)
{
  char *str = (char *)str_in;
  int i = 0;
  if (NULL != str && *str != '\0') {
    do {
      if (i >= LISTSIZE - 1) {
        printf("OVERFLOW --value in list lost!!\n");
        break;
      }
      buf[i++] = (unsigned char)atoi(str);
      while (isdigit(*str)) str++;
    } while (*str++ != '\0');
  }
  buf[i] = '\0';
  return i;
}
wxString _selSYcol(char *buf, bool bsectr, double valnmr) {
  wxString sym;
  if (!bsectr) {
    sym = _T(";SY(LITDEF11");
    if ('\0' == buf[1]) {
      if (strpbrk(buf, "\003"))
        sym = _T(";SY(LIGHTS11");
      else if (strpbrk(buf, "\004"))
        sym = _T(";SY(LIGHTS12");
      else if (strpbrk(buf, "\001\006\011"))
        sym = _T(";SY(LIGHTS13");
    } else {
      if ('\0' == buf[2]) {
        if (strpbrk(buf, "\001") && strpbrk(buf, "\003"))
          sym = _T(";SY(LIGHTS11");
        else if (strpbrk(buf, "\001") && strpbrk(buf, "\004"))
          sym = _T(";SY(LIGHTS12");
      }
    }
  }
  else
  {
    int radius = 3;
    if (valnmr > 0) {
      if (valnmr < 7.0)
        radius = 3;
      else if (valnmr < 15.0)
        radius = 10;
      else if (valnmr < 30.0)
        radius = 15;
      else
        radius = 20;
    }
    if ('\0' == buf[1]) {
      if (strpbrk(buf, "\003"))
        sym.Printf(_T(",LITRD, 2,0,360,%d,0"), radius + 1);
      else if (strpbrk(buf, "\004"))
        sym.Printf(_T(",LITGN, 2,0,360,%d,0"), radius);
      else if (strpbrk(buf, "\001\006\011"))
        sym.Printf(_T(",LITYW, 2,0,360,%d,0"), radius + 2);
      else if (strpbrk(buf, "\014"))
        sym.Printf(_T(",CHMGD, 2,0,360,%d,0"), radius + 3);
      else
        sym.Printf(_T(",CHMGD, 2,0,360,%d,0"), radius + 5);
    } else if ('\0' == buf[2])
    {
      if (strpbrk(buf, "\001") && strpbrk(buf, "\003"))
        sym.Printf(_T(",LITRD, 2,0,360,%d,0"), radius + 1);
      else if (strpbrk(buf, "\001") && strpbrk(buf, "\004"))
        sym.Printf(_T(",LITGN, 2,0,360,%d,0"), radius);
      else
        sym.Printf(_T(",CHMGD, 2,0,360,%d,0"), radius + 5);
    } else
      sym.Printf(_T(",CHMGD, 2,0,360,%d,0"), radius + 5);
    if (sym.Len()) sym.Prepend(_T(";CA(OUTLW, 4"));
  }
  return sym;
}
static wxString _LITDSN01(S57Obj *obj)
{
  char colist[20];
  wxString return_value;
  int litchr = -9;
  wxString spost(_T(""));
  GetIntAttr(obj, "LITCHR", litchr);
  bool b_grp2 = false;
  if (-9 != litchr) {
    switch (litchr) {
      case 1:
        return_value.Append(_T("F"));
        break;
      case 2:
        return_value.Append(_T("Fl"));
        break;
      case 3:
        return_value.Append(_T("LFl"));
        break;
      case 4:
        return_value.Append(_T("Q"));
        break;
      case 5:
        return_value.Append(_T("VQ"));
        break;
      case 6:
        return_value.Append(_T("UQ"));
        break;
      case 7:
        return_value.Append(_T("Iso"));
        break;
      case 8:
        return_value.Append(_T("Occ"));
        break;
      case 9:
        return_value.Append(_T("IQ"));
        break;
      case 10:
        return_value.Append(_T("IVQ"));
        break;
      case 11:
        return_value.Append(_T("IUQ"));
        break;
      case 12:
        return_value.Append(_T("Mo"));
        break;
      case 13:
        return_value.Append(_T("F + Fl"));
        b_grp2 = true;
        break;
      case 14:
        return_value.Append(_T("Fl + LFl"));
        b_grp2 = true;
        break;
      case 15:
        return_value.Append(_T("Occ + Fl"));
        b_grp2 = true;
        break;
      case 16:
        return_value.Append(_T("F + LFl"));
        b_grp2 = true;
        break;
      case 17:
        return_value.Append(_T("Al Occ"));
        break;
      case 18:
        return_value.Append(_T("Al LFl"));
        break;
      case 19:
        return_value.Append(_T("Al Fl"));
        break;
      case 20:
        return_value.Append(_T("Al Grp"));
        break;
      case 21:
        return_value.Append(_T("F"));
        spost = _T(" (vert)");
        break;
      case 22:
        return_value.Append(_T("F"));
        spost = _T(" (horz)");
        break;
      case 23:
        return_value.Append(_T("F"));
        spost = _T(" (vert)");
        break;
      case 24:
        return_value.Append(_T("F"));
        spost = _T(" (horz)");
        break;
      case 25:
        return_value.Append(_T("Q + LFl"));
        b_grp2 = true;
        break;
      case 26:
        return_value.Append(_T("VQ + LFl"));
        b_grp2 = true;
        break;
      case 27:
        return_value.Append(_T("UQ + LFl"));
        b_grp2 = true;
        break;
      case 28:
        return_value.Append(_T("Alt"));
        break;
      case 29:
        return_value.Append(_T("F + Alt"));
        b_grp2 = true;
        break;
      default:
        break;
    }
  }
  int nfirst_grp = -1;
  if (b_grp2) {
    wxString ret_new;
    nfirst_grp = return_value.Find(_T(" "));
    if (wxNOT_FOUND != nfirst_grp) {
      ret_new = return_value.Mid(0, nfirst_grp);
      ret_new.Append(_T("(?)"));
      ret_new.Append(return_value.Mid(nfirst_grp));
      return_value = ret_new;
      nfirst_grp += 1;
    }
  }
  char grp_str[20] = {'\0'};
  GetStringAttr(obj, "SIGGRP", grp_str, 19);
  if (strlen(grp_str)) {
    wxString ss(grp_str, wxConvUTF8);
    if (b_grp2) {
      wxStringTokenizer tkz(ss, _T("()"));
      int n_tok = 0;
      while (tkz.HasMoreTokens() && (n_tok < 2)) {
        wxString s = tkz.GetNextToken();
        if (s.Len()) {
          if ((n_tok == 0) && (nfirst_grp > 0)) {
            return_value.replace(nfirst_grp, 1, s, 0, s.firstCharBytes());
          } else {
            if (s != _T("1")) {
              return_value.Append(_T("("));
              return_value.Append(s);
              return_value.Append(_T(")"));
            }
          }
          n_tok++;
        }
      }
    } else {
      if (ss != _T("(1)")) return_value.Append(ss);
    }
  }
  char col_str[20] = {'\0'};
  double sectrTest;
  bool hasSectors = GetDoubleAttr(obj, "SECTR1", sectrTest);
  if (!hasSectors) {
    GetStringAttr(obj, "COLOUR", col_str, 19);
    int n_cols = 0;
    if (strlen(col_str)) n_cols = _parseList(col_str, colist, sizeof(colist));
    if (n_cols) return_value.Append(_T(" "));
    for (int i = 0; i < n_cols; i++) {
      switch (colist[i]) {
        case 1:
          return_value.Append(_T("W"));
          break;
        case 3:
          return_value.Append(_T("R"));
          break;
        case 4:
          return_value.Append(_T("G"));
          break;
        case 6:
          return_value.Append(_T("Y"));
          break;
        default:
          break;
      }
    }
  }
  double sigper = UNKNOWN;
  GetDoubleAttr(obj, "SIGPER", sigper);
  if (UNKNOWN != sigper) {
    wxString s;
    if (fabs(wxRound(sigper) - sigper) > 0.01)
      s.Printf(_T("%4.1fs"), sigper);
    else
      s.Printf(_T("%2.0fs"), sigper);
    s.Trim(false);
    s.Prepend(_T(" "));
    return_value.Append(s);
  }
  double height = UNKNOWN;
  GetDoubleAttr(obj, "HEIGHT", height);
  if (UNKNOWN != height) {
    wxString s;
    if (ps52plib->m_nHeightUnitDisplay == 1) {
      s.Printf(_T("%3.0fft"), height * (1.0 / 0.3048));
    } else {
      s.Printf(_T("%3.0fm"), height);
    }
    s.Trim(false);
    s.Prepend(_T(" "));
    return_value.Append(s);
  }
  double valnmr = UNKNOWN;
  GetDoubleAttr(obj, "VALNMR", valnmr);
  if (UNKNOWN != valnmr && !hasSectors) {
    wxString s;
    s.Printf(_T("%2.0fNm"), valnmr);
    s.Trim(false);
    s.Prepend(_T(" "));
    return_value.Append(s);
  }
  return_value.Append(spost);
  return return_value;
}
wxString LIGHTS06(void *param)
{
#define UNKNOWN_DOUBLE -9;
  wxString lights06;
  ObjRazRules *rzRules = (ObjRazRules *)param;
  S57Obj *obj = rzRules->obj;
  double valnmr = 9.0;
  GetDoubleAttr(obj, "VALNMR", valnmr);
  char catlitstr[20] = {'\0'};
  GetStringAttr(obj, "CATLIT", catlitstr, 19);
  char litvisstr[20] = {'\0'};
  ;
  GetStringAttr(obj, "LITVIS", litvisstr, 19);
  char catlit[LISTSIZE] = {'\0'};
  char litvis[LISTSIZE] = {'\0'};
  char col_str[20] = {'\0'};
  bool flare_at_45 = false;
  double sectr1 = UNKNOWN_DOUBLE;
  double sectr2 = UNKNOWN_DOUBLE;
  double sweep = 0.;
  char colist[LISTSIZE] = {'\0'};
  bool b_isflare = false;
  wxString orientstr;
  if (strlen(catlitstr)) {
    _parseList(catlitstr, catlit, sizeof(colist));
    if (strpbrk(catlit, "\010\013")) {
      lights06.Append(_T(";SY(LIGHTS82)"));
      goto l06_end;
    }
    if (strpbrk(catlit, "\011")) {
      lights06.Append(_T(";SY(LIGHTS81)"));
      goto l06_end;
    }
  }
  GetStringAttr(obj, "COLOUR", col_str, 19);
  if (strlen(col_str))
    _parseList(col_str, colist, sizeof(colist));
  else {
    colist[0] = '\014';
    colist[1] = '\000';
  }
  GetDoubleAttr(obj, "SECTR1", sectr1);
  GetDoubleAttr(obj, "SECTR2", sectr2);
  if ((-9 == sectr1) || (-9 == sectr2)) {
    wxString ssym;
    if (valnmr < 10.0) {
      ssym = _selSYcol(colist, 0, valnmr);
      b_isflare = true;
      flare_at_45 = false;
    } else {
      ssym = _selSYcol(colist, 1, valnmr);
      b_isflare = false;
    }
    if (strpbrk(catlit, "\001\016")) {
      if (orientstr.Len()) {
        lights06.Append(ssym);
        lights06.Append(orientstr);
        lights06.Append(
            _T(";TE('%03.0lf deg','ORIENT',3,3,3,'15110',3,1,CHBLK,23)" ));
      } else
        lights06.Append(_T(";SY(QUESMRK1)"));
    } else {
      lights06.Append(ssym);
      if (b_isflare) {
        if (flare_at_45)
          lights06.Append(_T(",45)"));
        else
          lights06.Append(_T(",135)"));
      }
    }
    goto l06_end;
  }
  if (-9 == sectr1) {
    sectr1 = 0.0;
    sectr2 = 0.0;
  } else
    sweep = (sectr1 > sectr2) ? sectr2 - sectr1 + 360 : sectr2 - sectr1;
  if (sweep < 1.0 || sweep == 360.0) {
    wxString ssym = _selSYcol(colist, 1, valnmr);
    lights06.Append(ssym);
    goto l06_end;
  }
  {
    double arc_radius = 20.;
    double sector_radius = 25.;
    if (valnmr > 0) {
      if (valnmr < 15.0)
        arc_radius = 10.;
      else if (valnmr < 30.0)
        arc_radius = 15.;
      else
        arc_radius = 20.;
    }
    char sym[80];
    strcpy(sym, ";CA(OUTLW, 4");
    if ('\0' == colist[1]) {
      if (strpbrk(colist, "\003"))
        strcat(sym, ",LITRD, 2");
      else if (strpbrk(colist, "\004"))
        strcat(sym, ",LITGN, 2");
      else if (strpbrk(colist, "\001\006\013"))
        strcat(sym, ",LITYW, 2");
      else
        strcat(sym, ",CHMGD, 2");
    } else if ('\0' == colist[2]) {
      if (strpbrk(colist, "\001") && strpbrk(colist, "\003"))
        strcat(sym, ",LITRD, 2");
      else if (strpbrk(colist, "\001") && strpbrk(colist, "\004"))
        strcat(sym, ",LITGN, 2");
      else
        strcat(sym, ",CHMGD, 2");
    } else
      strcat(sym, ",CHMGD, 2");
    if (strlen(litvisstr))
    {
      _parseList(litvisstr, litvis, sizeof(litvis));
      if (strpbrk(litvis, "\003\007\010")) strcpy(sym, ";CA(CHBLK, 4,CHBRN, 1");
    }
    if (sectr2 <= sectr1) sectr2 += 360;
    if (sectr1 > 180)
      sectr1 -= 180;
    else
      sectr1 += 180;
    if (sectr2 > 180)
      sectr2 -= 180;
    else
      sectr2 += 180;
    char arc_data[80];
    CPLsnprintf(arc_data, sizeof(arc_data), ",%5.1f, %5.1f, %5.1f, %5.1f", sectr1, sectr2, arc_radius,
            sector_radius);
    wxString ssym(sym, wxConvUTF8);
    ssym.Append(arc_data);
    lights06 = ssym;
    goto l06_end;
  }
l06_end:
  {
    bool isFirstSector = true;
    if (lastLat == obj->m_lat && lastLon == obj->m_lon) isFirstSector = false;
    lastLat = obj->m_lat;
    lastLon = obj->m_lon;
    wxString litdsn01 = _LITDSN01(obj);
    if (litdsn01.Len() && isFirstSector) {
      lastDescription = litdsn01;
      lights06.Append(_T(";TX('"));
      lights06.Append(litdsn01);
      if (flare_at_45)
        lights06.Append(_T("',3,3,3,'15110',2,-1,CHBLK,23)" ));
      else
        lights06.Append(_T("',3,2,3,'15110',2,0,CHBLK,23)" ));
    }
    if (!isFirstSector && lastDescription != litdsn01) {
      lastDescription = litdsn01;
      lights06.Append(_T(";TX('"));
      lights06.Append(litdsn01);
      lights06.Append(_T("',3,2,3,'15110',2,1,CHBLK,23)" ));
    }
  }
  lights06.Append('\037');
  return lights06;
}
wxString LIGHTS05(void *param)
{
  return LIGHTS06(param);
}
