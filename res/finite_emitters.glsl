// Cosine-weighted solid angle of an emitter triangle, integrated over
// directions above the receiver horizon. Endpoints are unit directions.
float projectedEdge(vec3 a, vec3 b, vec3 normal) {
    vec3 axis=cross(a,b);
    float cosine=clamp(dot(a,b),-1.0,1.0);
    float angleOverSine;
    if (cosine>0.95) {
        float t=1.0-cosine;
        angleOverSine=1.0+t*(1.0/3.0+t*2.0/15.0);
    } else {
        float sine=length(axis);
        angleOverSine=atan(sine,cosine)/max(sine,1e-12);
    }
    return dot(normal,axis)*angleOverSine;
}

float projectedTriangle(EmitterTriangle triangle, vec3 position, vec3 normal) {
    vec3 a=triangle.aCdf.xyz-position;
    vec3 b=triangle.bWeight.xyz-position;
    vec3 c=triangle.cArea.xyz-position;
    float ha=dot(a,normal), hb=dot(b,normal), hc=dot(c,normal);
    if (max(ha,max(hb,hc))<=0.0) return 0.0;
    // At contact a vertex has no direction from the receiver. A rounded
    // face-plane test can admit this grazing triangle even at exact contact.
    const float contactDistance2=1e-12;
    if (min(dot(a,a),min(dot(b,b),dot(c,c)))<=contactDistance2) return 0.0;
    float edgeSum;
    if (min(ha,min(hb,hc))>=0.0) {
        // The area approximation is accurate at small angular extents and
        // avoids cancellation between almost parallel spherical edges.
        vec3 center=(a+b+c)/3.0;
        float distance2=max(dot(center,center),1e-12);
        float edge2=max(dot(a-b,a-b),max(dot(b-c,b-c),dot(c-a,c-a)));
        float farWeight=smoothstep(16.0*edge2,36.0*edge2,distance2);
        float farIntegral=triangle.cArea.w*dot(normal,center)*
            max(dot(triangle.surfaceNormalMeta.xyz,-center),0.0)/(distance2*distance2);
        if (farWeight>=1.0) return farIntegral;
        a=normalize(a); b=normalize(b); c=normalize(c);
        edgeSum=projectedEdge(a,b,normal)+projectedEdge(b,c,normal)+projectedEdge(c,a,normal);
        return mix(max(-0.5*edgeSum,0.0),farIntegral,farWeight);
    }
    // Put the vertex on the opposite side of the horizon first, preserving
    // winding. Clipping leaves either a triangle or a quadrilateral.
    if ((ha>0.0)==(hb>0.0)) {
        vec3 v=c; c=b; b=a; a=v;
        float h=hc; hc=hb; hb=ha; ha=h;
    } else if ((ha>0.0)==(hc>0.0)) {
        vec3 v=b; b=c; c=a; a=v;
        float h=hb; hb=hc; hc=ha; ha=h;
    }
    vec3 ab=mix(a,b,ha/(ha-hb));
    vec3 ac=mix(a,c,ha/(ha-hc));
    if (min(dot(ab,ab),dot(ac,ac))<=contactDistance2) return 0.0;
    ab=normalize(ab); ac=normalize(ac);
    if (ha>0.0) {
        a=normalize(a);
        edgeSum=projectedEdge(a,ab,normal)+projectedEdge(ab,ac,normal)+projectedEdge(ac,a,normal);
    } else {
        b=normalize(b); c=normalize(c);
        edgeSum=projectedEdge(ab,b,normal)+projectedEdge(b,c,normal)+
                projectedEdge(c,ac,normal)+projectedEdge(ac,ab,normal);
    }
    return max(-0.5*edgeSum,0.0);
}

// Keep a bounded number of shadow rays. Each ray estimates visibility of the
// integrated emitter, so switching triangles cannot change unobstructed light.
vec3 finiteEmitterLighting(vec3 position, vec3 normal, bool dynamicOnly, out float potential) {
    potential=0.0;
    if (EMITTER_COUNT<=0 || EMITTER_TOTAL_WEIGHT<=0.0) return vec3(0.0);
    int count=min(EMITTER_COUNT,emitterTriangles.length());
    int groups=min(min(EMITTER_MESH_COUNT,count),emitterGroupEnd.length());
    if (groups<=0) return vec3(0.0);
    int budget=clamp(max(SHADOW_SAMPLE_COUNT,groups),1,MAX_SHADOW_SAMPLES);
    int strata=min(groups,budget);
    float rotation=JITTER_ENABLED!=0 ? hash13(position+float(FRAME_INDEX)*vec3(0.17,0.31,0.47)) : 0.0;
    vec3 result=vec3(0.0);
    for (int stratum=0;stratum<strata;++stratum) {
        int group=stratum;
        float groupScale=1.0;
        if (groups>budget) {
            float target=fract((float(stratum)+0.5)/float(budget)+rotation)*EMITTER_TOTAL_WEIGHT;
            int first=0, last=groups-1;
            while (first<last) {
                int mid=(first+last)/2;
                int bound=emitterGroupEnd[mid];
                if (bound<=0 || bound>count) return result;
                if (target<=emitterTriangles[bound-1].aCdf.w) last=mid;
                else first=mid+1;
            }
            group=first;
            int end=emitterGroupEnd[group];
            int begin=group==0?0:emitterGroupEnd[group-1];
            if (begin<0 || end<=begin || end>count || (group>0 && begin==0)) return result;
            float previous=group==0 ? 0.0 : emitterTriangles[begin-1].aCdf.w;
            float groupWeight=emitterTriangles[emitterGroupEnd[group]-1].aCdf.w-previous;
            groupScale=EMITTER_TOTAL_WEIGHT/max(float(budget)*groupWeight,1e-12);
        }
        int first=group==0 ? 0 : emitterGroupEnd[group-1];
        int end=emitterGroupEnd[group];
        if (first<0 || end<=first || end>count) continue;
        int rays=(budget+strata-1-stratum)/strata;
        int samples[MAX_SHADOW_SAMPLES];
        float integral=0.0;
        for (int face=first;face<end;) {
            EmitterTriangle head=emitterTriangles[face];
            int faceCount=int(head.surfaceNormalMeta.w);
            if (faceCount<1 || faceCount>end-face) break;
            int next=face+faceCount;
            if (dot(head.surfaceNormalMeta.xyz,position-head.surfaceCenterArea.xyz)>0.0) {
                for (int i=face;i<next;++i) {
                    float weight=projectedTriangle(emitterTriangles[i],position,normal);
                    if (weight<=0.0) continue;
                    bool firstSample=integral==0.0;
                    integral+=weight;
                    // Weighted reservoir sampling selects visibility endpoints
                    // on actual triangles, including disconnected light meshes.
                    float phase=hash13(vec3(float(i)+0.5,float(stratum)+0.5,rotation));
                    for (int ray=0;ray<rays;++ray) {
                        float u=fract((float(ray)+0.5)/float(rays)+phase);
                        if (firstSample || u*integral<weight) samples[ray]=i;
                    }
                }
            }
            face=next;
        }
        if (integral<=0.0) continue;
        vec3 incident=emitterTriangles[first].emission.rgb*(EMISSION_TRANSPORT_SCALE/PI*integral*groupScale);
        potential+=dot(incident,vec3(0.2126,0.7152,0.0722));
        int visible=0;
        for (int ray=0;ray<rays;++ray) {
            EmitterTriangle t=emitterTriangles[samples[ray]];
            vec3 point=(t.aCdf.xyz+t.bWeight.xyz+t.cArea.xyz)/3.0;
            if (rays>1 || JITTER_ENABLED!=0) {
                vec2 xi=fract(vec2(0.61803399,0.38196601)*(float(ray)+0.5)+rotation);
                float root=sqrt(xi.x);
                point=t.aCdf.xyz*(1.0-root)+t.bWeight.xyz*(root*(1.0-xi.y))+t.cArea.xyz*(root*xi.y);
            }
            float h=dot(normal,point-position);
            if (h<0.0) {
                vec3 top=t.aCdf.xyz;
                if (dot(normal,t.bWeight.xyz-top)>0.0) top=t.bWeight.xyz;
                if (dot(normal,t.cArea.xyz-top)>0.0) top=t.cArea.xyz;
                point=mix(point,top,clamp((-h+EPS)/max(dot(normal,top-point),EPS),0.0,1.0));
            }
            vec3 origin=position+normal*(4.0*EPS);
            vec3 delta=point-origin;
            float distance=length(delta);
            vec3 direction=delta/max(distance,EPS);
            float limit=max(distance-4.0*EPS,EPS);
            bool blocked=dynamicOnly ? bvhOccluded(origin,direction,limit,true) : sceneOccluded(origin,direction,limit);
            if (!blocked) ++visible;
        }
        result+=incident*(float(visible)/float(rays));
    }
    return result;
}

vec3 sampleFiniteEmitters(vec3 position, vec3 normal) {
    float potential;
    return finiteEmitterLighting(position,normal,false,potential);
}
