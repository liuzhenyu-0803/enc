/////////////////////////////////////////////////////////////////////////////
// Name:        bbox.cpp
// Author:      Klaas Holwerda
// Created:     XX/XX/XX
// Copyright:   2000 (c) Klaas Holwerda
// Licence:     wxWindows Licence
/////////////////////////////////////////////////////////////////////////////

void expandLightBounds(LightBounds& box,const LightBounds& other) {
  if (!box.valid) {
    box = other;
    return;
  }

  box.south = std::min(box.south, other.south);
  box.north = std::max(box.north, other.north);

  double minlons[2][3] = {{box.west}, {other.west}};
  double maxlons[2][3] = {{box.east}, {other.east}};

  for (int i = 0; i < 2; i++) {
    if (minlons[i][0] < 0) {
      minlons[i][1] = minlons[i][0] + 360;
      maxlons[i][1] = maxlons[i][0] + 360;
    } else {
      minlons[i][1] = minlons[i][0];
      maxlons[i][1] = maxlons[i][0];
    }

    if (maxlons[i][0] > 0) {
      minlons[i][2] = minlons[i][0] - 360;
      maxlons[i][2] = maxlons[i][0] - 360;
    } else {
      minlons[i][2] = minlons[i][0];
      maxlons[i][2] = maxlons[i][0];
    }
  }

  double d[3];
  double minlon[3], maxlon[3];

  for (int k = 0; k < 3; k++) {
    minlon[k] = std::min(minlons[0][k], minlons[1][k]);
    maxlon[k] = std::max(maxlons[0][k], maxlons[1][k]);

    double a = maxlon[k] + minlon[k];
    // eliminate cases where the average longitude falls outside of -180 to 180
    if (a <= -360 || a >= 360)
      d[k] = 360;
    else
      d[k] = maxlon[k] - minlon[k];
  }

  double epsilon =
      1e-2;  // because floating point rounding favor... d1, then d2 then d3
  d[1] += epsilon, d[2] += 2 * epsilon;
  int mink = 0;
  for (int k = 1; k < 3; k++)
    if (d[k] < d[mink]) mink = k;

  box.west = minlon[mink];
  box.east = maxlon[mink];
}
