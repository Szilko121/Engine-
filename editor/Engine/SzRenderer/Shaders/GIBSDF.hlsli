#ifndef SZ_GI_BSDF
#define SZ_GI_BSDF
// Original SzEngine opaque layered BSDF. All RGB values are linear.
// Sampling and evaluation share a mixture PDF; failed GGX samples terminate
// rather than being resampled (which would alter the PDF).
static const float GI_PI=3.14159265358979323846f;
struct GIBSDF {
    float3 baseColor;
    float3 f0;
    float metallic;
    float roughness;
    float coat;
    float coatRoughness;
};
float GILuminance(float3 x){return dot(x,float3(.2126f,.7152f,.0722f));}
float3 GIFresnel(float3 f0,float cosTheta){
    float x=1-saturate(cosTheta),x2=x*x;
    return f0+(1-f0)*x2*x2*x;
}
float GIGGX(float noh,float alpha){
    float a2=alpha*alpha;
    float d=noh*noh*(a2-1)+1;
    return a2/max(GI_PI*d*d,1e-16f);
}
float GIG1(float nov,float alpha){
    float a2=alpha*alpha;
    return 2*nov/max(nov+sqrt(a2+(1-a2)*nov*nov),1e-8f);
}
float GICoatTransmission(float cosine,float coat){
    return 1-coat*GIFresnel(.04f.xxx,cosine).x;
}
float3 GIProbabilities(GIBSDF m,float nov){
    float3 f=GIFresnel(m.f0,nov);
    float diffuse=GILuminance(m.baseColor*(1-m.metallic)*(1-f));
    float specular=GILuminance(f);
    float coat=m.coat*GIFresnel(.04f.xxx,nov).x;
    float3 w=max(float3(diffuse,specular,coat),0.0f);
    float sum=w.x+w.y+w.z;
    return sum>1e-8f?w/sum:float3(1,0,0);
}
float3 GIEvalBSDF(GIBSDF m,float3 n,float3 v,float3 l,out float pdf){
    pdf=0;
    float nov=dot(n,v),nol=dot(n,l);
    if(nov<=0||nol<=0)return 0;
    float3 h=v+l;float h2=dot(h,h);
    if(h2<1e-12f)return 0;
    h*=rsqrt(h2);
    float noh=saturate(dot(n,h)),voh=saturate(dot(v,h));
    if(noh<=0||voh<=0)return 0;
    float a=max(m.roughness*m.roughness,.001225f);
    float ac=max(m.coatRoughness*m.coatRoughness,.001225f);
    float3 f=GIFresnel(m.f0,voh);
    float d=GIGGX(noh,a),dc=GIGGX(noh,ac);
    float g=GIG1(nov,a)*GIG1(nol,a);
    float gc=GIG1(nov,ac)*GIG1(nol,ac);
    float3 diffuse=m.baseColor*(1-m.metallic)*(1-GIFresnel(m.f0,nov))*
        (1-GIFresnel(m.f0,nol))/GI_PI;
    float3 specular=f*d*g/max(4*nov*nol,1e-8f);
    float3 coat=m.coat*GIFresnel(.04f.xxx,voh)*dc*gc/max(4*nov*nol,1e-8f);
    float transmission=GICoatTransmission(nov,m.coat)*GICoatTransmission(nol,m.coat);
    float3 w=GIProbabilities(m,nov);
    pdf=w.x*nol/GI_PI+w.y*d*noh/(4*voh)+w.z*dc*noh/(4*voh);
    return ((diffuse+specular)*transmission+coat)*nol;
}
float3 GIBasisDirection(float3 n,float x,float y,float z){
    float3 up=abs(n.z)<.999f?float3(0,0,1):float3(1,0,0);
    float3 t=normalize(cross(up,n)),b=cross(n,t);
    return normalize(t*x+b*y+n*z);
}
bool GISampleBSDF(GIBSDF m,float3 n,float3 v,float3 xi,out float3 l,out float3 weight){
    l=0;weight=0;
    float nov=dot(n,v);
    if(nov<=0)return false;
    float3 w=GIProbabilities(m,nov);
    float phi=2*GI_PI*xi.y;
    float u=clamp(xi.z,0.0f,.99999994f);
    if(xi.x<w.x){
        float r=sqrt(u);
        l=GIBasisDirection(n,r*cos(phi),r*sin(phi),sqrt(1-u));
    }else{
        float roughness=xi.x<w.x+w.y?m.roughness:m.coatRoughness;
        float a=max(roughness*roughness,.001225f);
        float cosTheta=sqrt((1-u)/(1+(a*a-1)*u));
        float sinTheta=sqrt(max(0.0f,1-cosTheta*cosTheta));
        float3 h=GIBasisDirection(n,sinTheta*cos(phi),sinTheta*sin(phi),cosTheta);
        if(dot(v,h)<=0)return false;
        l=reflect(-v,h);
    }
    float pdf;
    float3 fcos=GIEvalBSDF(m,n,v,l,pdf);
    if(pdf<=1e-10f||!isfinite(pdf)||!all(isfinite(fcos)))return false;
    weight=fcos/pdf;
    return all(isfinite(weight))&&max(weight.x,max(weight.y,weight.z))>0;
}
#endif
