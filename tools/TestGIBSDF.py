"""CPU equation checks for GIBSDF.hlsli (no GPU or HLSL execution)."""
import math
import random
import unittest

PI = math.pi

def dot(a, b):
    return sum(x*y for x,y in zip(a,b))

def normalize(a):
    n = math.sqrt(dot(a,a))
    return tuple(x/n for x in a)

def fresnel(f0, cosine):
    x = (1-min(1,max(0,cosine)))**5
    return tuple(f+(1-f)*x for f in f0)

def ggx(noh, alpha):
    a2 = alpha*alpha
    return a2/max(PI*(noh*noh*(a2-1)+1)**2,1e-16)

def g1(nov, alpha):
    a2 = alpha*alpha
    return 2*nov/max(nov+math.sqrt(a2+(1-a2)*nov*nov),1e-8)

def luminance(c):
    return dot(c,(.2126,.7152,.0722))

def probabilities(m, nov):
    base,f0,metal,r,coat,rc=m
    f=fresnel(f0,nov)
    w=(luminance(tuple(b*(1-metal)*(1-k) for b,k in zip(base,f))),luminance(f),coat*fresnel((.04,)*3,nov)[0])
    total=sum(w)
    return tuple(x/total for x in w) if total>1e-8 else (1,0,0)

def evaluate(m,v,l):
    nov,nol=v[2],l[2]
    if min(nov,nol)<=0:return (0,0,0),0
    h=normalize(tuple(x+y for x,y in zip(v,l)))
    noh,voh=h[2],dot(v,h)
    if min(noh,voh)<=0:return (0,0,0),0
    base,f0,metal,r,coat,rc=m
    a,ac=max(r*r,.001225),max(rc*rc,.001225)
    d,dc=ggx(noh,a),ggx(noh,ac)
    f,fv,fl=fresnel(f0,voh),fresnel(f0,nov),fresnel(f0,nol)
    g,gc=g1(nov,a)*g1(nol,a),g1(nov,ac)*g1(nol,ac)
    fc=fresnel((.04,)*3,voh)[0]
    trans=(1-coat*fresnel((.04,)*3,nov)[0])*(1-coat*fresnel((.04,)*3,nol)[0])
    denom=max(4*nov*nol,1e-8)
    value=tuple(((b*(1-metal)*(1-x)*(1-y)/PI+k*d*g/denom)*trans+coat*fc*dc*gc/denom)*nol for b,x,y,k in zip(base,fv,fl,f))
    w=probabilities(m,nov)
    pdf=w[0]*nol/PI+w[1]*d*noh/(4*voh)+w[2]*dc*noh/(4*voh)
    return value,pdf

def sample(m,v,rng):
    w=probabilities(m,v[2])
    choose,angle,u=rng.random(),2*PI*rng.random(),rng.random()
    if choose<w[0]:
        r=math.sqrt(u)
        return r*math.cos(angle),r*math.sin(angle),math.sqrt(1-u)
    rough=m[3] if choose<w[0]+w[1] else m[5]
    a=max(rough*rough,.001225)
    z=math.sqrt((1-u)/(1+(a*a-1)*u))
    r=math.sqrt(max(0,1-z*z))
    h=(r*math.cos(angle),r*math.sin(angle),z)
    vh=dot(v,h)
    if vh<=0:return None
    l=tuple(2*vh*x-y for x,y in zip(h,v))
    return l if l[2]>0 else None

def integrate(m,v,steps=96):
    sums=[0.,0.,0.];pdf_sum=0.
    for i in range(steps):
        z=(i+.5)/steps
        r=math.sqrt(1-z*z)
        for j in range(2*steps):
            phi=2*PI*(j+.5)/(2*steps)
            val,pdf=evaluate(m,v,(r*math.cos(phi),r*math.sin(phi),z))
            for k in range(3):sums[k]+=val[k]
            pdf_sum+=pdf
    measure=2*PI/(2*steps*steps)
    return tuple(x*measure for x in sums),pdf_sum*measure

class TestBSDF(unittest.TestCase):
    def test_diffuse_limit(self):
        m=((.5,.25,.1),(0.,0.,0.),0.,1.,0.,1.)
        self.assertAlmostEqual(evaluate(m,(0,0,1),(0,0,1))[0][0],.5/PI)
    def test_reciprocity_and_nonnegative(self):
        m=((.8,.4,.1),(.4,.2,.06),.5,.38,.7,.42)
        rng=random.Random(18)
        for _ in range(200):
            v=normalize((rng.uniform(-1,1),rng.uniform(-1,1),rng.uniform(.1,1)))
            l=normalize((rng.uniform(-1,1),rng.uniform(-1,1),rng.uniform(.1,1)))
            a,p=evaluate(m,v,l);b,q=evaluate(m,l,v)
            self.assertGreaterEqual(min(*a,*b,p,q),0.)
            for x,y in zip(a,b):self.assertAlmostEqual(x/l[2],y/v[2],places=9)
    def test_sampling_matches_quadrature(self):
        cases=[(((.7,.3,.2),(.04,)*3,0.,.6,0.,.5),(0,0,1)),
               (((.9,.65,.3),(.9,.65,.3),1.,.45,0.,.5),normalize((.6,0,.8))),
               (((.6,.2,.1),(.04,)*3,0.,.5,1.,.45),normalize((.8,0,.6)))]
        rng=random.Random(42)
        count=40000
        for m,v in cases:
            exact,pdf_mass=integrate(m,v)
            total=[0.,0.,0.];accepted=0
            for _ in range(count):
                l=sample(m,v,rng)
                if l is None:continue
                value,pdf=evaluate(m,v,l)
                self.assertGreater(pdf,0.)
                for i,x in enumerate(value):total[i]+=x/pdf
                accepted+=1
            self.assertLessEqual(max(exact),1.02)
            self.assertLessEqual(pdf_mass,1.005)
            self.assertAlmostEqual(accepted/count,pdf_mass,delta=.015)
            for x,y in zip(total,exact):self.assertAlmostEqual(x/count,y,delta=.018)
    def test_mip_layout(self):
        for size in (128,512,1024,2048,4096):
            end=0
            for mip in range(size.bit_length()):
                side=size>>mip
                if not side:break
                offset=16*(size*size-side*side)//3
                self.assertEqual(offset,end)
                end+=4*side*side
            self.assertEqual(end,4*((4*size*size-1)//3))
    def test_russian_roulette_expectation(self):
        rng=random.Random(29)
        for peak in (.01,.2,.7,1.4):
            survival=min(.95,max(.05,peak))
            n=80000
            total=sum(peak/survival if rng.random()<survival else 0. for _ in range(n))/n
            self.assertAlmostEqual(total,peak,delta=max(.002,peak*.025))

if __name__=='__main__':
    unittest.main()
