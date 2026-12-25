// A zone is an exit chunk and a link maps a unit aperture between two zones.
// Geometry and shading rays use the identical transition as the fixed tick.
#if defined(FAST_VIEW) && !defined(FAST_SSBO)
// A read-only view of the same 16-byte geometry words. Keep integer BVH
// metadata bit-exact, including subnormal bit patterns on mobile drivers.
layout(binding=5) uniform usamplerBuffer portalGeometry;
vec4 geometryWord(int i) { return uintBitsToFloat(texelFetch(portalGeometry,i)); }
int geometryWords() { return textureSize(portalGeometry); }
#elif !defined(NATIVE_VIEW)
layout(std430,binding=7) readonly buffer PortalGeometry { vec4 pg[]; };
vec4 geometryWord(int i) { return pg[i]; }
int geometryWords() { return pg.length(); }
#endif
layout(std430,binding=8) readonly buffer PortalState { vec4 ps[]; };
uniform int PORTALS_ACTIVE;
uniform vec3 PORTAL_ORIGIN_OFFSET;
uniform int PORTAL_ROOT_ZONE;
uniform int PORTAL_ZONE_COUNT;
bool validPortalZone(int zone) {
    return zone>=0 && zone<PORTAL_ZONE_COUNT && zone<ps.length()/5;
}
int portalSpanCount(ivec2 span,int stride) {
    int words=ps.length();
    return span.x>=0 && span.x<=words && span.y>=0 && span.y<=(words-span.x)/stride ? span.y : 0;
}
bool validPortalWords(int offset,int count) {
    return offset>=0 && offset<=ps.length()-count;
}
const int PORTAL_HOPS = 3;
#if defined(PORTAL_VIEW) || defined(PORTAL_REFERENCE)
uniform int cameraHops;
#endif
const float PORTAL_EPS = 0.002;
const float PORTAL_FAR = 1e6;
vec4 portalCameraFog=vec4(0,0,0,1);

void addPortalFog(int zone,float distance) {
    if (!validPortalZone(zone)) return;
    int header=floatBitsToInt(ps[zone*5+4].w);
    if (!validPortalWords(header,1)) return;
    int word=floatBitsToInt(ps[header].w);
    if (!validPortalWords(word,1)) return;
    vec4 fog=ps[word];
    if(fog.w<=0.0) return;
    float opacity=clamp(distance/fog.w,0.0,1.0);
    portalCameraFog.rgb+=portalCameraFog.a*opacity*fog.rgb;
    portalCameraFog.a*=1.0-opacity;
}

mat3 portalBasis(int index) {
    return mat3(ps[index].xyz,ps[index+1].xyz,ps[index+2].xyz);
}

bool periodicBoundary(int link) { return ps[link+2].w!=0.0; }

// The ray parameter is in the incident world's metres, even after a
// nonuniform inverse transform. A sphere's exit root is never a crossing.
float apertureDistance(int link,vec3 origin,vec3 direction) {
    mat3 inverseBasis = portalBasis(link+2);
    vec3 o = inverseBasis*(origin-ps[link].xyz), d = inverseBasis*direction;
    if (ps[link].w == 0.0) {
        if (abs(d.z)<1e-8) return PORTAL_FAR;
        float t = -o.z/d.z;
        // At a cell corner the offset from the first wrap can put us a
        // fraction of a millimetre past the second, perpendicular boundary.
        if (periodicBoundary(link)) {
            if (d.z>=0.0) return PORTAL_FAR;
            if (t>=-PORTAL_EPS*1.01 && all(lessThanEqual(abs(o.xy+t*d.xy),vec2(1.00001))))
                return max(0.00001,t);
            return PORTAL_FAR;
        }
        if (t>0.00001 && all(lessThanEqual(abs(o.xy+t*d.xy),vec2(1)))) return t;
    } else {
        float a=dot(d,d), b=dot(o,d), c=dot(o,o)-1.0, disc=b*b-a*c;
        if (c>0.0 && b<0.0 && disc>0.0) {
            float t=c/(-b+sqrt(disc));
            if (t>0.00001) return t;
        }
    }
    return PORTAL_FAR;
}

#ifndef NATIVE_VIEW
int nearestAperture(int zone,vec3 origin,vec3 direction,inout float limit) {
    if (!validPortalZone(zone)) return -1;
    ivec2 links=floatBitsToInt(ps[zone*5].xy);
    links.y=portalSpanCount(links,11);
    int best=-1;
    for (int i=0;i<links.y;++i) {
        int link=links.x+i*11;
        float t=apertureDistance(link,origin,direction);
        if (t<limit) { limit=t; best=link; }
    }
    return best;
}

bool portalBlocks(vec3 origin,vec3 direction,float distance) {
    if (PORTALS_ACTIVE==0) return false;
    return nearestAperture(PORTAL_ROOT_ZONE,origin+PORTAL_ORIGIN_OFFSET,direction,distance)>=0;
}

void traverseAperture(int link,float t,inout int zone,inout vec3 origin,inout vec3 direction) {
    mat3 transform=portalBasis(link+5);
    origin=ps[link+1].xyz+transform*((origin-ps[link].xyz)+direction*t);
    direction=normalize(transform*direction);
    origin+=direction*PORTAL_EPS;
    zone=int(ps[link+1].w);
}

// Source-space lighting consults a small directional field baked with the full
// destination tracer below. Primary views and reference paths trace live rays.
vec4 portalTexture(int id,vec2 uv) {
    if (id>=32 && id<1024) return contentTexel(id,uv);
#ifdef PORTAL_REFERENCE
    if (id==3) return textureLod(GRID_TEXTURE,uv,0);
    if (id==4) return textureLod(GRASS_TEXTURE,uv,0);
    if (id==5) return textureLod(STONE_TEXTURE,uv,0);
    if (id==6) return textureLod(ROOF_TEXTURE,uv,0);
#else
    switch(id) {
    case 1: return textureLod(hitTextures[0],uv,0);
    case 2: return textureLod(hitTextures[1],uv,0);
    case 3: return textureLod(hitTextures[2],uv,0);
    case 4: return textureLod(hitTextures[3],uv,0);
    case 5: return textureLod(hitTextures[4],uv,0);
    case 6: return textureLod(hitTextures[5],uv,0);
    }
#endif
    return vec4(1);
}

struct PortalHit {
    float t;
    vec3 normal;
    vec3 albedo;
    vec3 emission;
    float reflectivity;
};

bool portalTriangle(vec3 origin,vec3 direction,vec3 a,vec3 b,vec3 c,float limit,
                    out float t,out vec2 uv,out vec3 normal) {
    vec3 e1=b-a,e2=c-a,p=cross(direction,e2);
    float det=dot(e1,p);
    if (abs(det)<1e-8) return false;
    vec3 s=origin-a,q=cross(s,e1);
    uv=vec2(dot(s,p),dot(direction,q))/det;
    if (min(uv.x,uv.y)<-0.00001 || uv.x+uv.y>1.00001) return false;
    t=dot(e2,q)/det;
    if (t<=0.00001 || t>=limit) return false;
    normal=normalize(cross(e1,e2));
    if (dot(normal,direction)>0.0) normal=-normal;
    return true;
}

int portalMeshHit(int zone,vec3 origin,vec3 direction,inout PortalHit hit,
                  bool anyHit,out vec2 bary) {
    if (!validPortalZone(zone)) return -1;
    ivec2 offsets=floatBitsToInt(ps[zone*5].zw);
    int nodeCount=floatBitsToInt(ps[zone*5+1].w);
    if (nodeCount<=0) return -1;
    // Each zone packs 7 vec4s per triangle followed by 3 per BVH node.
    // Check spans without multiplying untrusted counts or crossing a zone.
    if (offsets.x<0 || offsets.y<offsets.x || offsets.y>geometryWords() ||
        nodeCount>(geometryWords()-offsets.y)/3) return -1;
    int triangles=(offsets.y-offsets.x)/7;
    vec3 invDir=mix(vec3(1),vec3(-1),lessThan(direction,vec3(0)))/max(abs(direction),vec3(1e-12));
    int index=0,best=-1;
    while (index<nodeCount) {
        int node=offsets.y+index*3;
        vec3 t0=(geometryWord(node).xyz-origin)*invDir,t1=(geometryWord(node+1).xyz-origin)*invDir;
        vec3 lower=min(t0,t1),upper=max(t0,t1);
        ivec2 meta=floatBitsToInt(geometryWord(node+2).zw);
        bool inside=min(min(upper.x,upper.y),upper.z)>=max(max(max(lower.x,lower.y),lower.z),0.0)
                    && max(max(lower.x,lower.y),lower.z)<hit.t;
        if (!inside && meta.y==0) {
            if (meta.x<=index || meta.x>nodeCount) break;
            index=meta.x;
            continue;
        }
        ++index;
        if (!inside || meta.y==0) continue;
        if (meta.x<0 || meta.x>triangles || meta.y<0 || meta.y>triangles-meta.x) break;
        for (int j=0;j<meta.y;++j) {
            int tri=offsets.x+(meta.x+j)*7;
            float t; vec2 uv; vec3 normal;
            if (!portalTriangle(origin,direction,geometryWord(tri).xyz,geometryWord(tri+1).xyz,geometryWord(tri+2).xyz,hit.t,t,uv,normal)) continue;
            vec4 textureC=geometryWord(tri+6);
            int textureId=int(textureC.z);
            if(textureId>=32 && textureId<1024) {
                vec4 textureAB=geometryWord(tri+5);
                vec2 coords=textureAB.xy*(1.0-uv.x-uv.y)+textureAB.zw*uv.x+textureC.xy*uv.y;
                if(contentTexel(textureId,coords).a<0.5) continue;
            }
            hit.t=t; hit.normal=normal; bary=uv; best=tri;
            if (anyHit) return tri;
        }
    }
    return best;
}

// Remote players retain the same flat-capped cylinder as the native player mesh.
float portalCylinder(vec3 o,vec3 d,float radius,float height,out vec3 normal) {
    float best=PORTAL_FAR,a=dot(d.xz,d.xz),b=dot(o.xz,d.xz),c=dot(o.xz,o.xz)-radius*radius;
    float disc=b*b-a*c;
    if (a>1e-10 && disc>=0.0) {
        vec2 roots=(-b+vec2(-1,1)*sqrt(disc))/a;
        for(int i=0;i<2;++i) {
            vec3 p=o+d*roots[i];
            if(roots[i]>PORTAL_EPS && roots[i]<best && p.y>=0 && p.y<=height) {
                best=roots[i]; normal=normalize(vec3(p.x,0,p.z));
            }
        }
    }
    if(abs(d.y)>1e-10) for(int i=0;i<2;++i) {
        float t=(float(i)*height-o.y)/d.y; vec2 p=o.xz+t*d.xz;
        if(t>PORTAL_EPS && t<best && dot(p,p)<=radius*radius) { best=t; normal=vec3(0,2*i-1,0); }
    }
    return best;
}

bool portalBodyHit(int zone,vec3 o,vec3 d,inout PortalHit hit,bool anyHit) {
    if (!validPortalZone(zone)) return false;
    ivec2 bodies=floatBitsToInt(ps[zone*5+3].zw);
    bodies.y=portalSpanCount(bodies,2);
    bool found=false;
    for(int i=0;i<bodies.y;++i) {
        int b=bodies.x+2*i; vec3 n;
        float t=portalCylinder(o-ps[b].xyz,d,ps[b].w,ps[b+1].w,n);
        if (t>=hit.t) continue;
        hit.t=t; hit.normal=n; hit.albedo=ps[b+1].rgb; hit.reflectivity=0; hit.emission=vec3(0);
        found=true; if(anyHit) break;
    }
    return found;
}

void portalSpriteHit(int zone,vec3 o,vec3 d,inout PortalHit hit) {
    if (!validPortalZone(zone)) return;
    ivec2 span=floatBitsToInt(ps[zone*5+4].xy);
    span.y=portalSpanCount(span,4);
    for(int i=0;i<span.y;++i) {
        int s=span.x+4*i;
        vec3 center=ps[s].xyz, right=ps[s+1].xyz, up=ps[s+2].xyz;
        if(ps[s].w>0.0) {
            vec3 towards=o-center;
            if(ps[s].w==1.0) towards.y=0;
            if(dot(towards,towards)<1e-9) towards=-d;
            vec3 side=cross(vec3(0,1,0),towards);
            right=dot(side,side)>1e-9?normalize(side):vec3(1,0,0);
            up=normalize(cross(towards,right));
        }
        vec3 n=cross(right,up);
        float divisor=dot(n,d);
        if(abs(divisor)<1e-7) continue;
        float t=dot(center-o,n)/divisor;
        if(t<=PORTAL_EPS || t>=hit.t || min(abs(ps[s+1].w),abs(ps[s+2].w))==0) continue;
        vec3 p=o+t*d-center;
        vec2 uv=0.5+0.5*vec2(dot(p,right)/ps[s+1].w,-dot(p,up)/ps[s+2].w);
        if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1)))) continue;
        vec4 texel=portalTexture(int(ps[s+3].w),uv);
        if(texel.a<0.5) continue;
        hit.t=t; hit.normal=divisor<0.0?n:-n;
        hit.albedo=vec3(0); hit.reflectivity=0; hit.emission=pow(texel.rgb,vec3(2.2))*ps[s+3].rgb;
    }
}

float portalDiffuseFill(int zone) {
    int points=floatBitsToInt(ps[zone*5+4].w);
    if (points<0 || points>=ps.length()) return 0.0;
    int fog=floatBitsToInt(ps[points].w);
    return fog>=0 && fog<ps.length()-1 ? ps[fog+1].x : 0.0;
}

vec3 portalSky(int zone,vec3 d,bool background) {
    int id=floatBitsToInt(ps[zone*5+4].z);
    if(id>=32 && id<1024) {
        if (background) return 0.55*pow(contentTexel(id,contentSkyUV(d)).rgb,vec3(2.2));
        return contentSkyLight(id,d,ps[zone*5+2].rgb,ps[zone*5+1].rgb);
    }
    if(d.y<=0 && !background) return vec3(0);
    vec3 top=ps[zone*5+1].rgb,bottom=ps[zone*5+2].rgb;
    if(background) {
        // Match the native sky's display-space gradient across a crop.
        float h=clamp(d.y*1.45,0.0,1.0);
        vec3 a=pow(bottom/0.55,vec3(1.0/2.2)), b=pow(top/0.55,vec3(1.0/2.2));
        return 0.55*pow(mix(a,b,h*(2.0-h)),vec3(2.2));
    }
    return mix(bottom,top,sqrt(clamp(d.y,0.0,1.0)));
}

bool remoteOccluded(int zone,vec3 o,vec3 d,float limit) {
    PortalHit hit; hit.t=limit;
    vec2 ignored;
    if(portalMeshHit(zone,o,d,hit,true,ignored)>=0 || portalBodyHit(zone,o,d,hit,true)) return true;
    return nearestAperture(zone,o,d,limit)>=0;
}

#ifndef PORTAL_VIEW
bool sceneOccluded(vec3 origin,vec3 direction,float maximumDistance);
#endif
vec3 portalImageLight(int zone,vec3 p,vec3 n,int budget,bool root) {
    if (!validPortalZone(zone)) return vec3(0);
    int descriptor=floatBitsToInt(ps[zone*5+4].w);
    if (!validPortalWords(descriptor,1)) return vec3(0);
    ivec2 images=floatBitsToInt(ps[descriptor].yz);
    images.y=portalSpanCount(images,3);
    vec3 result=vec3(0);
    for (int i=0;i<images.y;++i) {
        int image=images.x+3*i;
        ivec4 route=floatBitsToInt(ps[image]);
        if(route.w<=0 || route.w>min(budget,PORTAL_HOPS)) continue;
        vec3 delta=ps[image+1].xyz-p;
        if(dot(delta,delta)>ps[image+2].x) continue;
        float limit=length(delta);
        if(limit<=PORTAL_EPS) continue;
        vec3 d=delta/limit;
        float cosine=dot(n,d);
        if(cosine<=0.0) continue;
        vec3 o=p,virtualReceiver=p;
        int current=zone;
        float jacobian=1.0;
        bool visible=true;
        for(int k=0;k<route.w;++k) {
            int cut=route[k];
            if (!validPortalWords(cut,11)) { visible=false;break; }
            float t=apertureDistance(cut,o,d);
            if(t>=limit || t>=PORTAL_FAR) { visible=false;break; }
            bool blocked;
#ifndef PORTAL_VIEW
            if(root && k==0) blocked=sceneOccluded(o-PORTAL_ORIGIN_OFFSET,d,t-PORTAL_EPS);
            else
#endif
            blocked=remoteOccluded(current,o,d,t-PORTAL_EPS);
            if(blocked) { visible=false;break; }
            mat3 m=portalBasis(cut+5);
            float scale=length(m*d);
            jacobian*=scale*scale*scale/abs(determinant(m));
            virtualReceiver=ps[cut+1].xyz+m*(virtualReceiver-ps[cut].xyz);
            traverseAperture(cut,t,current,o,d);
            limit=(limit-t)*scale-PORTAL_EPS;
        }
        if(!visible || limit<=0.0) continue;
        int lamp=floatBitsToInt(ps[image+1].w);
        if (!validPortalWords(lamp,3)) continue;
        vec3 incidentDirection;float dist;
        vec3 value=punctualSample(ps[lamp],ps[lamp+1],ps[lamp+2].rgb,virtualReceiver,d,incidentDirection,dist);
        if(any(greaterThan(value,vec3(0))) && !remoteOccluded(current,o,d,limit-PORTAL_EPS))
            result+=value*(cosine*jacobian);
    }
    return result;
}

vec3 rootPortalPoints(vec3 p,vec3 n) {
    if(PORTALS_ACTIVE==0) return vec3(0);
    return portalImageLight(PORTAL_ROOT_ZONE,p+PORTAL_ORIGIN_OFFSET+n*(4.0*PORTAL_EPS),n,PORTAL_HOPS,true);
}

#ifndef PORTAL_LIGHTFIELD
vec3 remotePunctual(int zone,vec3 p,vec3 n) {
    if (!validPortalZone(zone)) return vec3(0);
    int start=floatBitsToInt(ps[zone*5+4].w);
    if (!validPortalWords(start,1)) return vec3(0);
    int count=portalSpanCount(ivec2(start+1,floatBitsToInt(ps[start].x)),3);
    vec3 result=vec3(0);
    for (int i=0;i<count;++i) {
        int k=start+1+3*i;
        vec3 d; float t;
        vec3 incident=punctualSample(ps[k],ps[k+1],ps[k+2].rgb,p,n,d,t);
#ifdef FAST_VIEW
        result+=incident;
#else
        if(any(greaterThan(incident,vec3(0))) && !remoteOccluded(zone,p,d,t-PORTAL_EPS)) result+=incident;
#endif
    }
    return result;
}

vec3 remoteDiffuse(int zone,vec3 p,vec3 normal,float samplePhase) {
    vec3 result=remotePunctual(zone,p,normal);
#ifdef FAST_VIEW
    vec3 hemi=mix(ps[zone*5+2].rgb,ps[zone*5+1].rgb,0.5+0.5*normal.y);
    result+=hemi*(0.38+0.23*normal.y+0.58*max(0.0,dot(normal,normalize(vec3(0.4375,1,0.25)))));
#else
    vec3 u=normalize(cross(abs(normal.y)<0.99?vec3(0,1,0):vec3(1,0,0),normal)),v=cross(normal,u);
    for(int i=0;i<4;++i) {
        float r=sqrt((float(i)+0.5)/4.0),angle=6.2831853*fract(float(i)*0.61803399+samplePhase);
        vec3 d=u*(r*cos(angle))+v*(r*sin(angle))+normal*sqrt(1.0-r*r);
        if((d.y>0.0 || floatBitsToInt(ps[zone*5+4].z)>=32) && !remoteOccluded(zone,p,d,PORTAL_FAR))
            result+=0.25*portalSky(zone,d,false);
    }
#endif
    ivec2 lights=floatBitsToInt(ps[zone*5+3].xy);
    lights.y=portalSpanCount(lights,6);
    for(int i=0;i<lights.y;) {
        int lamp=lights.x+6*i;
        int faceCount=int(ps[lamp+5].w);
        if(faceCount<=0 || faceCount>lights.y-i) break;
        i+=faceCount;
        // Integrate each coplanar face with its own solid-angle geometry.
        vec3 delta=ps[lamp+4].xyz-p;
        float squared=max(dot(delta,delta),0.00001),dist=sqrt(squared);
        vec3 d=delta/dist;
        float measure=max(dot(d,normal),0.0)*max(dot(-d,ps[lamp+5].xyz),0.0);
        if(measure>0.0
#ifndef FAST_VIEW
            && !remoteOccluded(zone,p,d,dist-PORTAL_EPS)
#endif
        )
            result+=ps[lamp+3].rgb*(24.0*measure*ps[lamp+4].w/(3.14159265*squared));
    }
    return result;
}

#ifdef PORTAL_REFERENCE
float remoteRandom(inout uint seed) {
    seed=seed*747796405u+2891336453u;
    uint word=((seed>>((seed>>28u)+4u))^seed)*277803737u;
    return float((word>>22u)^word)*(1.0/4294967296.0);
}

vec3 remoteDirectEmitter(int zone,vec3 p,vec3 n,inout uint seed) {
    ivec2 range=floatBitsToInt(ps[zone*5+3].xy);
    range.y=portalSpanCount(range,6);
    if(range.y==0) return vec3(0);
    float total=ps[range.x+6*(range.y-1)].w;
    float selected=remoteRandom(seed)*total;
    int lo=0,hi=range.y-1;
    while(lo<hi) { int mid=(lo+hi)/2; if(ps[range.x+6*mid].w<selected) lo=mid+1; else hi=mid; }
    int lamp=range.x+6*lo;
    float root=sqrt(remoteRandom(seed)),v=remoteRandom(seed);
    vec3 point=ps[lamp].xyz*(1.0-root)+ps[lamp+1].xyz*(root*(1.0-v))+ps[lamp+2].xyz*(root*v);
    vec3 delta=point-p;
    float d2=dot(delta,delta);
    if(d2<PORTAL_EPS*PORTAL_EPS) return vec3(0);
    float dist=sqrt(d2); vec3 d=delta/dist;
    float cosine=max(dot(n,d),0.0)*max(dot(ps[lamp+5].xyz,-d),0.0);
    if(cosine<=0.0 || remoteOccluded(zone,p,d,dist-PORTAL_EPS)) return vec3(0);
    float invPdf=total*ps[lamp+2].w/max(ps[lamp+1].w,1e-12);
    return ps[lamp+3].rgb*(24.0*cosine*invPdf/(3.14159265*d2));
}
#endif

vec3 portalTrace(int firstLink,float entry,vec3 origin,vec3 direction,float samplePhase,bool display,int bounceLimit,
                 bool cameraRay,out bool sky) {
    int zone=PORTAL_ROOT_ZONE,link=firstLink,hops=0;
    vec3 throughput=vec3(1);
    vec3 accumulated=vec3(0);
#ifdef PORTAL_REFERENCE
    uint seed=floatBitsToUint(samplePhase)^floatBitsToUint(direction.x*117.0+direction.z*17.0);
    bool emitterVisible=true;
    int bounces=0;
#endif
    sky=false;
    int hopBudget=PORTAL_HOPS;
#if defined(PORTAL_VIEW) || defined(PORTAL_REFERENCE)
    if(cameraRay) hopBudget=cameraHops;
#endif
    for(int event=0;event<8;++event) {
        if(link>=0) {
            if(cameraRay) addPortalFog(zone,entry);
            if(hops>=hopBudget) {
                // The last copy meets the horizon. Indirect rays still
                // terminate at the transport budget, without adding energy.
                if(cameraRay && periodicBoundary(link)) {
                    sky=true;
                    return portalSky(zone,direction,true);
                }
                return accumulated;
            }
            traverseAperture(link,entry,zone,origin,direction);
            ++hops;
            if (!validPortalZone(zone)) return accumulated;
#ifdef PORTAL_REFERENCE
            emitterVisible=true;
#endif
        }
        PortalHit hit; hit.t=PORTAL_FAR; hit.reflectivity=0; hit.emission=vec3(0); hit.albedo=vec3(0);
        vec2 uv;
        int tri=portalMeshHit(zone,origin,direction,hit,false,uv);
        if(tri>=0) {
            vec4 uvAB=geometryWord(tri+5),uvC=geometryWord(tri+6);
            vec2 coords=uvAB.xy*(1.0-uv.x-uv.y)+uvAB.zw*uv.x+uvC.xy*uv.y;
            hit.albedo=geometryWord(tri+3).rgb*pow(portalTexture(int(uvC.z),coords).rgb,vec3(2.2));
            hit.reflectivity=geometryWord(tri+3).w;
        }
        ivec2 lights=floatBitsToInt(ps[zone*5+3].xy);
    lights.y=portalSpanCount(lights,6);
        for(int i=0;i<lights.y;++i) {
            int l=lights.x+6*i; float t; vec3 n;
            if(portalTriangle(origin,direction,ps[l].xyz,ps[l+1].xyz,ps[l+2].xyz,hit.t,t,uv,n)) {
                hit.t=t; hit.normal=n; hit.emission=24.0*ps[l+3].rgb; hit.reflectivity=0; hit.albedo=vec3(0);
            }
        }
        portalBodyHit(zone,origin,direction,hit,false);
        portalSpriteHit(zone,origin,direction,hit);
        entry=hit.t;
        link=nearestAperture(zone,origin,direction,entry);
        if(link>=0) continue;
        if(cameraRay) {
            addPortalFog(zone,hit.t);
#ifdef PORTAL_VIEW
            if (unlitCamera!=0 && hit.t<PORTAL_FAR)
                return any(greaterThan(hit.emission,vec3(0))) ? hit.emission : hit.albedo*ps[zone*5+2].w;
#endif
            cameraRay=false;
        }
        if(hit.t>=PORTAL_FAR) {
            sky=display && all(equal(throughput,vec3(1)));
            return accumulated+throughput*portalSky(zone,direction,sky);
        }
#ifdef PORTAL_REFERENCE
        if(any(greaterThan(hit.emission,vec3(0)))) return accumulated+(emitterVisible?throughput*hit.emission:vec3(0));
        origin+=direction*hit.t+hit.normal*(PORTAL_EPS*3.0);
        if(remoteRandom(seed)<hit.reflectivity) {
            direction=reflect(direction,hit.normal);
            emitterVisible=true;
        } else {
            accumulated+=throughput*hit.albedo*(vec3(portalDiffuseFill(zone))+remoteDirectEmitter(zone,origin,hit.normal,seed)+
                                               remotePunctual(zone,origin,hit.normal)+
                                               portalImageLight(zone,origin,hit.normal,PORTAL_HOPS-hops,false));
            throughput*=hit.albedo;
            vec3 u=normalize(cross(abs(hit.normal.y)<0.99?vec3(0,1,0):vec3(1,0,0),hit.normal));
            float r=sqrt(remoteRandom(seed)),phi=6.2831853*remoteRandom(seed);
            direction=u*(r*cos(phi))+cross(hit.normal,u)*(r*sin(phi))+hit.normal*sqrt(1.0-r*r);
            emitterVisible=false;
        }
        if(++bounces>=bounceLimit) return accumulated;
#elif defined(FAST_VIEW)
        if(any(greaterThan(hit.emission,vec3(0)))) return hit.emission;
        return hit.albedo*(vec3(portalDiffuseFill(zone)+0.08*ps[zone*5+2].w)+
                          remoteDiffuse(zone,origin+direction*hit.t,hit.normal,samplePhase));
#else
        if(any(greaterThan(hit.emission,vec3(0)))) return throughput*hit.emission;
        origin+=direction*hit.t+hit.normal*(PORTAL_EPS*3.0);
        if(hit.reflectivity>0.5) {
            throughput*=hit.albedo*hit.reflectivity;
            direction=reflect(direction,hit.normal);
            continue;
        }
        return throughput*hit.albedo*(vec3(portalDiffuseFill(zone))+remoteDiffuse(zone,origin,hit.normal,samplePhase)+
               portalImageLight(zone,origin,hit.normal,PORTAL_HOPS-hops,false)+0.08*ps[zone*5+2].w);
#endif
    }
    return accumulated;
}

vec3 portalRadiance(int link,float entry,vec3 o,vec3 d,float phase,bool display,out bool sky) {
    return portalTrace(link,entry,o,d,phase,display,5,display,sky);
}

bool portalReferenceIncoming(vec3 o,vec3 d,float limit,float phase,int bounces,bool primary,out vec3 light) {
    if(PORTALS_ACTIVE==0) return false;
    o+=PORTAL_ORIGIN_OFFSET;
    int link=nearestAperture(PORTAL_ROOT_ZONE,o,d,limit);
    if(link<0) return false;
    bool sky;
    if(primary) portalCameraFog=vec4(0,0,0,1);
    light=portalTrace(link,limit,o,d,phase,false,bounces,primary,sky);
    return true;
}
#else
layout(binding=12) uniform sampler2D PORTAL_LIGHT;
const int portalAngles=16,portalPositions=3;

vec2 portalDirUv(vec3 d) {
    vec3 oct=d/(abs(d.x)+abs(d.y)+abs(d.z));
    return (oct.z>=0?oct.xy:(1.0-abs(oct.yx))*mix(vec2(1),vec2(-1),lessThan(oct.xy,vec2(0))))*0.5+0.5;
}

vec3 portalRadiance(int link,float t,vec3 o,vec3 d,float phase,bool display,out bool sky) {
    sky=false;
    mat3 inverseBasis=portalBasis(link+2);
    vec3 local=inverseBasis*((o-ps[link].xyz)+t*d);
    vec2 aperture=local.xy;
    if(ps[link].w!=0.0) {
        vec3 axis=normalize(inverseBasis*d);
        vec3 u=normalize(cross(abs(axis.y)<0.99?vec3(0,1,0):vec3(1,0,0),axis));
        aperture=vec2(dot(local,u),dot(local,cross(axis,u)));
    }
    vec2 grid=clamp((aperture*0.5+0.5)*float(portalPositions)-0.5,0.0,float(portalPositions-1));
    ivec2 p=ivec2(grid);
    vec2 f=fract(grid);
    int index=(link-floatBitsToInt(ps[5*PORTAL_ROOT_ZONE].x))/11;
    vec2 angular=vec2(0.5)+portalDirUv(d)*float(portalAngles-1);
    vec2 size=vec2(textureSize(PORTAL_LIGHT,0));
    int columns=int(size.x)/(portalPositions*portalAngles);
    if (columns<=0 || size.y<portalPositions*portalAngles) return vec3(0);
    ivec2 tile=ivec2(index%columns,index/columns);
    vec3 color=vec3(0);
    for(int y=0;y<2;++y) for(int x=0;x<2;++x) {
        ivec2 q=min(p+ivec2(x,y),ivec2(portalPositions-1));
        vec2 pixel=angular+vec2(q+tile*portalPositions)*float(portalAngles);
        color+=textureLod(PORTAL_LIGHT,pixel/size,0).rgb*(x==0?1.0-f.x:f.x)*(y==0?1.0-f.y:f.y);
    }
    return color;
}

bool portalIncoming(vec3 o,vec3 d,float limit,float phase,out vec3 light) {
    if(PORTALS_ACTIVE==0) return false;
    o+=PORTAL_ORIGIN_OFFSET;
    int link=nearestAperture(PORTAL_ROOT_ZONE,o,d,limit);
    if(link<0) return false;
    bool sky;
    light=portalRadiance(link,limit,o,d,phase,false,sky);
    return true;
}
#endif

#if !defined(PORTAL_VIEW) && !defined(PORTAL_REFERENCE)
bool sceneOccluded(vec3 origin,vec3 direction,float maximumDistance);

// Integrate radiance over the apparent solid angle of each opening. Sampling
// a containing cone avoids the inverse-square singularity of aperture-area
// samples when the receiver approaches the opening. Misses contribute zero.
vec3 portalIrradiance(vec3 surface,vec3 normal) {
    if(PORTALS_ACTIVE==0) return vec3(0);
    if (!validPortalZone(PORTAL_ROOT_ZONE)) return vec3(0);
    ivec2 links=floatBitsToInt(ps[5*PORTAL_ROOT_ZONE].xy);
    links.y=portalSpanCount(links,11);
    vec3 origin=surface+normal*(4.0*PORTAL_EPS);
    vec3 o=origin+PORTAL_ORIGIN_OFFSET, result=vec3(0);
    for(int i=0;i<links.y;++i) {
        int link=links.x+i*11;
        vec3 delta=ps[link].xyz-o;
        mat3 basis=portalBasis(link+8);
        float radius;
        if(ps[link].w==0.0) radius=max(length(basis[0]+basis[1]),length(basis[0]-basis[1]));
        else {
            mat3 gram=transpose(basis)*basis;
            radius=sqrt(max(max(dot(abs(gram[0]),vec3(1)),dot(abs(gram[1]),vec3(1))),dot(abs(gram[2]),vec3(1))));
        }
        float dist=length(delta);
        if(dot(normal,delta)<-radius || dist<0.00001) continue;
        float ratio=radius/max(dist,0.00001);
        float angleSpan=ratio>=1.0?2.0:ratio*ratio/(1.0+sqrt(max(0.0,1.0-ratio*ratio)));
        vec3 axis=delta/dist;
        vec3 side=normalize(cross(abs(axis.y)<0.99?vec3(0,1,0):vec3(1,0,0),axis));
        vec3 up=cross(axis,side);
        for(int j=0;j<8;++j) {
            float c=1.0-angleSpan*((float(j)+0.5)/8.0),s=sqrt(max(0.0,1.0-c*c));
            float phi=6.2831853*fract((float(j)+0.5)*0.61803399);
            vec3 d=c*axis+s*(cos(phi)*side+sin(phi)*up);
            float cosine=dot(normal,d);
            if(cosine<=0.0) continue;
            float t=apertureDistance(link,o,d);
            if(t>=PORTAL_FAR || sceneOccluded(origin,d,max(0.0,t-PORTAL_EPS))) continue;
            bool sky;
            result+=portalRadiance(link,t,o,d,0.5,false,sky)*(2.0*angleSpan*cosine/8.0);
        }
    }
    return result+rootPortalPoints(surface,normal);
}
#endif
#endif // !NATIVE_VIEW
