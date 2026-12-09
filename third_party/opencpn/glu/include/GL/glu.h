// SENC 只在 CPU 上分解轮廓。这个私有声明头允许同一细分器在没有桌面 GL 的宿主中编译。
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned char GLboolean;
typedef unsigned int GLenum;
typedef float GLfloat;
typedef double GLdouble;
typedef struct GLUtesselator GLUtesselator;
typedef void (*_GLUfuncptr)(void);

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_LINE_LOOP 2
#define GL_TRIANGLES 4
#define GL_TRIANGLE_STRIP 5
#define GL_TRIANGLE_FAN 6

#define GLU_INVALID_ENUM                   100900
#define GLU_INVALID_VALUE                  100901
#define GLU_OUT_OF_MEMORY                  100902
#define GLU_TESS_BEGIN                     100100
#define GLU_TESS_VERTEX                    100101
#define GLU_TESS_END                       100102
#define GLU_TESS_ERROR                     100103
#define GLU_TESS_EDGE_FLAG                 100104
#define GLU_TESS_COMBINE                   100105
#define GLU_TESS_BEGIN_DATA                100106
#define GLU_TESS_VERTEX_DATA               100107
#define GLU_TESS_END_DATA                  100108
#define GLU_TESS_ERROR_DATA                100109
#define GLU_TESS_EDGE_FLAG_DATA            100110
#define GLU_TESS_COMBINE_DATA              100111
#define GLU_TESS_WINDING_RULE              100140
#define GLU_TESS_BOUNDARY_ONLY             100141
#define GLU_TESS_TOLERANCE                 100142
#define GLU_TESS_ERROR1                    100151
#define GLU_TESS_ERROR2                    100152
#define GLU_TESS_ERROR3                    100153
#define GLU_TESS_ERROR4                    100154
#define GLU_TESS_ERROR5                    100155
#define GLU_TESS_ERROR6                    100156
#define GLU_TESS_ERROR7                    100157
#define GLU_TESS_ERROR8                    100158
#define GLU_TESS_MISSING_BEGIN_POLYGON     100151
#define GLU_TESS_MISSING_BEGIN_CONTOUR     100152
#define GLU_TESS_MISSING_END_POLYGON       100153
#define GLU_TESS_MISSING_END_CONTOUR       100154
#define GLU_TESS_COORD_TOO_LARGE           100155
#define GLU_TESS_NEED_COMBINE_CALLBACK     100156
#define GLU_TESS_WINDING_ODD               100130
#define GLU_TESS_WINDING_NONZERO           100131
#define GLU_TESS_WINDING_POSITIVE          100132
#define GLU_TESS_WINDING_NEGATIVE          100133
#define GLU_TESS_WINDING_ABS_GEQ_TWO       100134
#define GLU_TESS_MAX_COORD 1.0e150

// 单独命名以便宿主也能链接其自己的 GLU API。
#define gluNewTess enc_senc_gluNewTess
#define gluDeleteTess enc_senc_gluDeleteTess
#define gluGetTessProperty enc_senc_gluGetTessProperty
#define gluTessProperty enc_senc_gluTessProperty
#define gluTessNormal enc_senc_gluTessNormal
#define gluTessCallback enc_senc_gluTessCallback
#define gluTessVertex enc_senc_gluTessVertex
#define gluTessBeginPolygon enc_senc_gluTessBeginPolygon
#define gluTessBeginContour enc_senc_gluTessBeginContour
#define gluTessEndContour enc_senc_gluTessEndContour
#define gluTessEndPolygon enc_senc_gluTessEndPolygon

extern void gluDeleteTess (GLUtesselator* tess);
extern void gluGetTessProperty (GLUtesselator* tess, GLenum which, GLdouble* data);
extern GLUtesselator* gluNewTess (void);
extern void gluTessBeginContour (GLUtesselator* tess);
extern void gluTessBeginPolygon (GLUtesselator* tess, void* data);
extern void gluTessCallback (GLUtesselator* tess, GLenum which, _GLUfuncptr CallBackFunc);
extern void gluTessEndContour (GLUtesselator* tess);
extern void gluTessEndPolygon (GLUtesselator* tess);
extern void gluTessNormal (GLUtesselator* tess, GLdouble valueX, GLdouble valueY, GLdouble valueZ);
extern void gluTessProperty (GLUtesselator* tess, GLenum which, GLdouble data);
extern void gluTessVertex (GLUtesselator* tess, GLdouble *location, void* data);

#ifdef __cplusplus
}
#endif
