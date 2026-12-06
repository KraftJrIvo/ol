// Virtual-camera rays keep their depth parameter after affine portal mapping.
// Clip at the first destination shell intersection, including ellipsoids.
uniform vec4 exitEye; // xyz in aperture coordinates, w = 0/off, 1/flat, 2/sphere
uniform vec3 exitForward, exitRight, exitUp;
uniform vec4 exitViewport; // reciprocal target size, camera near/far
float exitDepth() {
    if (exitEye.w == 0.0) return 0.0;
    vec2 ndc = 2.0 * gl_FragCoord.xy * exitViewport.xy - 1.0;
    vec3 d = exitForward + ndc.x*exitRight + ndc.y*exitUp;
    vec3 o = exitEye.xyz;
    if (exitEye.w == 1.0) return abs(d.z)>1e-9 ? max(0.0,-o.z/d.z) : 0.0;
    float a=dot(d,d), b=dot(o,d), c=dot(o,o)-1.0;
    float disc=b*b-a*c;
    return c>0.0 && b<0.0 && disc>0.0 ? c/(-b+sqrt(disc)) : 0.0;
}
bool beforeExit(float z) {
    if (exitEye.w==0.0) return false;
    float nearZ=exitViewport.z, farZ=exitViewport.w;
    float depth=nearZ*farZ / (farZ-z*(farZ-nearZ));
    return depth < exitDepth() + 0.0005;
}
float exitFogDistance(float distance) {
    return distance * max(0.0,1.0-exitDepth()*gl_FragCoord.w);
}
