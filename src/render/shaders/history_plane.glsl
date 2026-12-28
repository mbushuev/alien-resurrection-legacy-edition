// Relative inverse-depth gradient per guest pixel at q in the previous
// camera. Its rows are orthogonal up to GTE rounding but have different
// lengths due to pixel aspect. Use their reciprocal squared lengths.
vec2 old_slope(vec3 N,vec3 q) {
    vec3 n;
    for(int k=0;k<3;k++) {
        vec3 row=u.old_view[k].xyz;
        n[k]=dot(row,N)/dot(row,row);
    }
    float d=dot(n,q);
    return n.xy*q.z/(u.old_cam.zw*(abs(d)>1e-6 ? d : 1e-6));
}
