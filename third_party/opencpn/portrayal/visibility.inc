/***************************************************************************
 *
 * Project:  OpenCPN
 * Purpose:  S52 Presentation Library
 * Authors:   David Register
 *            Jesper Weissglas
 *
 ***************************************************************************
 *   Copyright (C) 2010 by David S. Register                               *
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
 *   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301,  USA.         *
 **************************************************************************/

// SPDX-License-Identifier: GPL-2.0-or-later
// OpenCPN Release_5.14.2, libs/s52plib/src/s52plib.cpp.
bool ObjectRenderCheckCat(ObjRazRules *rzRules) {
  g_scaminScale = 1.0;

  if (rzRules->obj == NULL) return false;

  bool b_catfilter = true;
  bool b_visible = false;

  //      Do Object Type Filtering
  DisCat obj_cat = rzRules->obj->m_DisplayCat;

  //  Meta object filter.
  // Applied when showing display category OTHER, and
  // only for objects whose decoded S52 display category (by LUP) is also OTHER
  if (m_nDisplayCategory == OTHER) {
    if (OTHER == obj_cat) {
      if (!strncmp(rzRules->LUP->OBCL, "M_", 2)) {
        if (!m_bShowMeta)
          return false;
        else {
          if (!strncmp(rzRules->LUP->OBCL, "M_QUAL", 6) && !m_qualityOfDataOn)
            return false;
        }
      }
    }
  } else {
    // We want to filter out M_NSYS objects everywhere except "OTHER" category
    if (!strncmp(rzRules->LUP->OBCL, "M_", 2))
      if (!m_bShowMeta) return false;
  }

#ifdef __OCPN__ANDROID__
  // We want to filter out M_NSYS objects on Android, as they are of limited use
  // on a phone/tablet
  if (!strncmp(rzRules->LUP->OBCL, "M_", 2))
    if (!m_bShowMeta) return false;
#endif

  if (m_nDisplayCategory == MARINERS_STANDARD) {
    if (-1 == rzRules->obj->iOBJL) UpdateOBJLArray(rzRules->obj);

    if (DISPLAYBASE == obj_cat) {  // always display individual objects that
                                   // were moved to DISPLAYBASE by CS Procedures
      b_visible = true;
      b_catfilter = false;
    } else if (!((OBJLElement *)(pOBJLArray->Item(rzRules->obj->iOBJL)))
                    ->nViz) {
      b_catfilter = false;
    }
  }

  else if (m_nDisplayCategory == OTHER) {
    if ((DISPLAYBASE != obj_cat) && (STANDARD != obj_cat) &&
        (OTHER != obj_cat)) {
      b_catfilter = false;
    }
  }

  else if (m_nDisplayCategory == STANDARD) {
    if ((DISPLAYBASE != obj_cat) && (STANDARD != obj_cat)) {
      b_catfilter = false;
    }
  } else if (m_nDisplayCategory == DISPLAYBASE) {
    if (DISPLAYBASE != obj_cat) {
      b_catfilter = false;
    }
  }

  //  Soundings override
  if (!strncmp(rzRules->LUP->OBCL, "SOUNDG", 6)) b_catfilter = m_bShowSoundg;

  if (b_catfilter) {
    b_visible = true;

    //      SCAMIN Filtering
    //      Implementation note:
    //      According to S52 specs, SCAMIN must not apply to GROUP1 objects,
    //      Meta Objects or DisplayCategoryBase objects. Occasionally, an ENC
    //      will encode a spurious SCAMIN value for one of these objects. see,
    //      for example, US5VA18M, in OpenCPN SENC as Feature 350(DEPARE), LNAM
    //      = 022608187ED20ACC. We shall explicitly ignore SCAMIN filtering for
    //      these types of objects.

    if (m_bUseSCAMIN) {
      if ((DISPLAYBASE == rzRules->LUP->DISC) ||
          (PRIO_GROUP1 == rzRules->LUP->DPRI))
        b_visible = true;
      else {
        //                if( vp->chart_scale > rzRules->obj->Scamin ) b_visible
        //                = false;

        double zoom_mod = (double)m_chart_zoom_modifier_vector;

        double modf = zoom_mod / 5.;  // -1->1
        double mod = pow(8., modf);
        mod = wxMax(mod, .2);
        mod = wxMin(mod, 8.0);

        if (mod > 1) {
          if (vp_plib.chart_scale > rzRules->obj->Scamin * mod)
            b_visible = false;  // definitely invisible
          else {
            //  Theoretically invisible, however...
            //  In the "zoom modified" scale region,
            //  we render the symbol at reduced size, scaling down to no less
            //  than half normal size.

            if (vp_plib.chart_scale > rzRules->obj->Scamin) {
              double xs = vp_plib.chart_scale - rzRules->obj->Scamin;
              double xl = (rzRules->obj->Scamin * mod) - rzRules->obj->Scamin;
              g_scaminScale = 1.0 - (0.5 * xs / xl);
            }
          }
        } else {
          if (vp_plib.chart_scale > rzRules->obj->Scamin) b_visible = false;
        }
      }

      // Check for SUPER_SCAMIN, apply if enabled
      if (m_bUseSUPER_SCAMIN) {
        if (rzRules->obj->SuperScamin < 0) {
          if ((strncmp(rzRules->obj->FeatureName, "LNDARE", 6) &&
               strncmp(rzRules->obj->FeatureName, "DEPARE", 6) &&
               strncmp(rzRules->obj->FeatureName, "SWPARE", 6) &&
               strncmp(rzRules->obj->FeatureName, "RECTRK", 6) &&
               strncmp(rzRules->obj->FeatureName, "TSS", 3) &&
               strncmp(rzRules->obj->FeatureName, "TSEZNE", 6) &&
               strncmp(rzRules->obj->FeatureName, "DRGARE", 6) &&
               strncmp(rzRules->obj->FeatureName, "COALNE", 6)) ||
              (!strncmp(rzRules->obj->FeatureName, "LNDARE", 6) &&
               (rzRules->LUP->ruleList->ruleType != RUL_ARE_CO))) {
            double chart_ref_scale = rzRules->obj->m_chart_context->chart_scale;

            // Is the ENC cell SCAMIN for this object un-defined?
            if (rzRules->obj->Scamin >
                1e8) {  // undefined default value is 1e8+2
              // Get the scale of the ENC, and establish SUPERSCAMIN
              double super_scamin = chart_ref_scale * 4;
              rzRules->obj->SuperScamin = super_scamin;
            }
            if (rzRules->obj->Scamin >
                9e6) {  // Presumed undefined value for Greek ENC Lights
              // Get the scale of the ENC, and establish SUPERSCAMIN
              double super_scamin = chart_ref_scale * 2;
              rzRules->obj->SuperScamin = super_scamin;
            }
            if (!strncmp(rzRules->obj->FeatureName, "SOUNDG", 6)) {
              if (rzRules->obj->Scamin >
                  4e6) {  // Presumed undefined value for Greek ENC soundings
                // Get the scale of the ENC, and establish SUPERSCAMIN
                double super_scamin = chart_ref_scale * 2;
                rzRules->obj->SuperScamin = super_scamin;
              }
            }
          }
        }

        // Make the test
        if ((rzRules->obj->SuperScamin > 0) &&
            (vp_plib.chart_scale > rzRules->obj->SuperScamin))
          b_visible = false;
      }

      //      On the other hand, $TEXTS features need not really be displayed at
      //      all scales, always To do so makes a very cluttered display
      if ((!strncmp(rzRules->LUP->OBCL, "$TEXTS", 6)) &&
          (vp_plib.chart_scale > rzRules->obj->Scamin))
        b_visible = false;
    }

    return b_visible;
  }

  return b_visible;
}
