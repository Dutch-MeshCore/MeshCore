/* ---------- neighbours ----------
   The Neighbours tab: a list, and a map without a background, because the page
   may load nothing from another website. scripts/webconfig_pages.py puts this
   file into the page. Tests: scripts/tests/webui_neighbours.test.js

   Positions are in millionths of a degree, distances in km. Drawing units: the
   size of the box, the radius of the outer ring, the least distance between two
   dots. Above NB_FAR km a position is more likely wrong than heard directly. */
var NB_BOX=360,NB_RING=160,NB_GAP=18,NB_FAR=200;

// Flat earth: at 200 km less than 2% off, up to 69 degrees north.
function nbOffset(self,pos){
  var lon=(pos[1]-self[1])/1e6;
  if(lon>180)lon-=360;
  if(lon<-180)lon+=360;
  return{x:lon*111.2*Math.cos(self[0]/1e6*Math.PI/180),y:(pos[0]-self[0])/1e6*111.2};
}
function nbScale(km){
  var steps=[0.1,0.2,0.5,1,2,5,10,20,50],i=0;
  while(i<8&&km>steps[i]*4)i++;
  return{step:steps[i],rings:Math.max(1,Math.ceil(km/steps[i]))};
}
function nbPlace(data){
  var seen={},near=[],max=0,mid=NB_BOX/2;
  var items=data.list.map(function(n){
    var c=seen[n.key]=(seen[n.key]||0)+1;
    var it={id:n.key+(c>1?"/"+c:""),key:n.key,name:n.name,snr:n.snr4/4,age:n.age,km:null,dir:"",
      state:!data.self?"noself":n.pos?"map":"none"};
    if(it.state==="map"){
      var o=nbOffset(data.self,n.pos);
      it.km=Math.sqrt(o.x*o.x+o.y*o.y);
      it.dir=["N","NE","E","SE","S","SW","W","NW"][Math.round(Math.atan2(o.x,o.y)/Math.PI*4+8)%8];
      if(it.km>NB_FAR)it.state="far";
      else{max=Math.max(max,it.km);near.push({id:it.id,km:it.km,o:o})}
    }
    return it;
  });
  function byId(a,b){return a.id<b.id?-1:1}
  // Not by age: a dot may only move when a position changes.
  near.sort(function(a,b){return a.km-b.km||byId(a,b)});
  items.sort(function(a,b){return(a.age==null)-(b.age==null)||a.age-b.age||byId(a,b)});
  var s=nbScale(max),k=NB_RING/(s.step*s.rings),taken=[{x:mid,y:mid}];
  near.forEach(function(n){
    var t=nbFree(taken,mid+n.o.x*k,mid-n.o.y*k);
    t.id=n.id;taken.push(t);
  });
  return{self:data.self,step:s.step,rings:s.rings,items:items,dots:taken.slice(1)};
}
// The true spot tx,ty, or the first free spot on ever wider circles around it.
function nbFree(taken,tx,ty){
  for(var n=0;;n++)for(var i=0;i<(n?12*n:1);i++){
    var a=i*Math.PI/6/(n||1),x=tx+9*n*Math.sin(a),y=ty-9*n*Math.cos(a);
    // 1e-6: two spots exactly NB_GAP apart may come out a rounding error closer
    if(Math.min(x,y)>=NB_GAP/2&&Math.max(x,y)<=NB_BOX-NB_GAP/2&&taken.every(function(t){
      return Math.sqrt((t.x-x)*(t.x-x)+(t.y-y)*(t.y-y))>=NB_GAP-1e-6;
    }))return{x:x,y:y,tx:tx,ty:ty};
  }
}
function nbNearest(dots,x,y){
  var best=24,id=null;
  dots.forEach(function(d){
    var r=Math.sqrt((d.x-x)*(d.x-x)+(d.y-y)*(d.y-y));
    if(r<=best){best=r;id=d.id}
  });
  return id;
}
