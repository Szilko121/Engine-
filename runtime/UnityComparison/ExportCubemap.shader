Shader "Hidden/MyEngineExportCubemap" {
    SubShader {
        Pass {
            Cull Off ZWrite Off ZTest Always
            CGPROGRAM
            #pragma vertex vert_img
            #pragma fragment frag
            #include "UnityCG.cginc"
            samplerCUBE _Sky;
            float4 frag(v2f_img i) : SV_Target {
                float longitude=(i.uv.x-0.5)*2*UNITY_PI;
                float latitude=(i.uv.y-0.5)*UNITY_PI;
                float3 direction=float3(sin(longitude)*cos(latitude),sin(latitude),cos(longitude)*cos(latitude));
                return texCUBElod(_Sky,float4(direction,0));
            }
            ENDCG
        }
    }
}
