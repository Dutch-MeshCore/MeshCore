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
// Spaces and signs that only steer the writing direction show nothing.
function nbShows(name){
  return/[^\s\u0000-\u001f\u007f-\u009f\u00ad\u034f\u061c\u115f\u1160\u180b-\u180e\u200b-\u200f\u202a-\u202e\u2060-\u206f\u2800\u3164\ufe00-\ufe0f\uffa0]/.test(name);
}
function nbPlace(data){
  var seen={},near=[],max=0,mid=NB_BOX/2;
  var items=data.list.map(function(n){
    var c=seen[n.key]=(seen[n.key]||0)+1;
    var it={id:n.key+(c>1?"/"+c:""),key:n.key,name:nbShows(n.name)?n.name:"",snr:n.snr4/4,age:n.age,km:null,dir:"",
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

// Names come from other people's radios: they are only ever set as text.
var nb={on:false,busy:false,timer:0,visit:0,sel:null,data:null,drawn:"",rows:{}};

function nbAdd(parent,tag,attrs,text){
  var svg=/^(svg|g|circle|path|text)$/.test(tag);
  var e=svg?document.createElementNS("http://www.w3.org/2000/svg",tag):document.createElement(tag);
  for(var k in attrs)e.setAttribute(k,attrs[k]);
  if(text!=null)e.textContent=text;
  if(parent)parent.appendChild(e);
  return e;
}
function nbText(e,text){if(e.textContent!==text)e.textContent=text}
function nbInfo(text){nbText($("#nb-info"),text)}

function nbAge(s){
  if(s==null)return"last heard: unknown";
  if(s<60)return"just now";
  if(s<3600)return Math.floor(s/60)+" min ago";
  return s<172800?Math.floor(s/3600)+" h ago":Math.floor(s/86400)+" days ago";
}
function nbWhere(it){
  if(it.state==="none")return"no position";
  if(it.state==="far")return"position unlikely ("+Math.round(it.km)+" km)";
  if(it.state!=="map")return"";
  var km=Math.round(it.km*10)/10;
  return(km<10?km:Math.round(km))+" km"+(km?" "+it.dir:"");
}
// The signal shows in the shape too, not only in the colour: 0 a full dot from
// 0 dB, 1 a ring with a core from -10 dB, 2 an open ring below. 3 is this node.
function nbKind(snr){return snr>=0?0:snr>=-10?1:2}
function nbMark(parent,kind,x,y,r){
  var g=nbAdd(parent,"g",{"class":"nb-k"+kind});
  if(kind===3)nbAdd(g,"path",{"class":"nb-full",d:"M"+x+" "+(y-r)+"l"+r+" "+r+"l-"+r+" "+r+"l-"+r+"-"+r+"z"});
  else nbAdd(g,"circle",{"class":kind?"nb-open":"nb-full",cx:x,cy:y,r:kind?r-1.25:r});
  if(kind===1)nbAdd(g,"circle",{"class":"nb-full",cx:x,cy:y,r:r*0.4});
}
function nbIcon(parent,kind){
  nbMark(nbAdd(parent,"svg",{"class":"nb-icon",viewBox:"0 0 18 18","aria-hidden":"true"}),kind,9,9,kind===3?9:7);
}

// The distances of the rings stand below the node, or in the first of these
// directions where no dot covers them, or else in the one with the most room.
function nbSide(p){
  var best=-1,side;
  [[0,1],[0.7,0.7],[-0.7,0.7],[0.7,-0.7],[-0.7,-0.7]].forEach(function(s){
    var room=26;
    for(var i=1;i<=p.rings;i++)p.dots.forEach(function(d){
      var r=NB_RING*i/p.rings,x=NB_BOX/2+r*s[0]-d.x,y=NB_BOX/2+r*s[1]-d.y;
      room=Math.min(room,Math.sqrt(x*x+y*y));
    });
    if(room>best){best=room;side=s}
  });
  return side;
}
function nbMap(p){
  var box=$("#nb-map"),by={},moved=false;
  p.items.forEach(function(it){by[it.id]=it});
  // Ages change with every answer, the map hardly ever does.
  var there=p.self&&p.dots.length>0,now=JSON.stringify([p.self,p.items.length>0,p.step,p.rings,nb.sel,p.dots.map(function(d){
    return[d,nbKind(by[d.id].snr),by[d.id].name];
  })]);
  if(now===nb.drawn)return;
  nb.drawn=now;box.textContent="";
  if(!p.self)nbAdd(box,"p",{"class":"note"},"Set the latitude and longitude of this node on the Radio tab to see the map.");
  if(there)moved=nbDraw(box,p,by);
  if(!p.items.length)return;
  // The rows of the list have the same marks, so also without a map
  var key=nbAdd(box,"div",{"class":"nb-key"});
  ["SNR 0 dB or higher","-10 to 0 dB","below -10 dB","this node"].forEach(function(text,kind){
    if(kind===3&&!there)return;
    var s=nbAdd(key,"span");
    nbIcon(s,kind);nbAdd(s,"span",{},text);
  });
  if(moved)nbAdd(key,"span",{},"A line leads from a moved dot to its real place.");
}
// Draws the map, and tells whether a dot was moved.
function nbDraw(box,p,by){
  var mid=NB_BOX/2,moved=false;
  var svg=nbAdd(box,"svg",{"class":"nb-svg",viewBox:"0 0 "+NB_BOX+" "+NB_BOX,role:"img",
    "aria-label":"Map with "+p.dots.length+" neighbour"+(p.dots.length===1?"":"s")+" around this node. The list below has the same facts."});
  var side=nbSide(p);
  for(var i=1;i<=p.rings;i++){
    var r=NB_RING*i/p.rings;
    nbAdd(svg,"circle",{"class":"nb-ring",cx:mid,cy:mid,r:r});
    nbAdd(svg,"text",{x:mid+r*side[0],y:mid+r*side[1]+4.5},Math.round(p.step*i*10)/10+" km");
  }
  nbAdd(svg,"text",{x:mid,y:14},"N");
  p.dots.forEach(function(d){
    if(d.x===d.tx&&d.y===d.ty)return;
    moved=true;
    nbAdd(svg,"path",{"class":"nb-line",d:"M"+d.tx+" "+d.ty+"L"+d.x+" "+d.y});
  });
  nbMark(svg,3,mid,mid,9);
  // The selected one last, on top of the others
  p.dots.slice().sort(function(a,b){return(a.id===nb.sel)-(b.id===nb.sel)}).forEach(function(d){
    var on=d.id===nb.sel,g=nbAdd(svg,"g",{"class":"nb-dot"+(on?" nb-on":"")});
    if(on)nbAdd(g,"circle",{"class":"nb-halo",cx:d.x,cy:d.y,r:13});
    nbMark(g,nbKind(by[d.id].snr),d.x,d.y,on?10:7);
    if(!on)return;
    var name=by[d.id].name||by[d.id].key,e=nbAdd(g,"text",{"class":"nb-name"},name);
    // Too long for the map: cut it, but never in the middle of a sign.
    while(name&&e.getComputedTextLength()>NB_BOX-12){
      name=name.slice(0,-1).replace(/[\ud800-\udbff]$|\s+$/,"");
      e.textContent=name+"…";
    }
    var half=e.getComputedTextLength()/2+6;
    // Above or below the dot: where it covers fewer dots, or else away from the middle
    var x=Math.min(Math.max(d.x,half),NB_BOX-half);
    function covers(y){
      return(y<9||y>NB_BOX-9?99:0)+p.dots.filter(function(o){return Math.abs(o.x-x)<half+7&&Math.abs(o.y-y)<16}).length;
    }
    var more=covers(d.y-24)-covers(d.y+24),up=more?more<0:d.y<mid;
    e.setAttribute("x",x);e.setAttribute("y",d.y+(up?-19:29));
  });
  svg.addEventListener("click",function(ev){
    var b=svg.getBoundingClientRect(),k=NB_BOX/b.width;
    var id=nbNearest(p.dots,(ev.clientX-b.left)*k,(ev.clientY-b.top)*k);
    if(id)nbSelect(id);
  });
  return moved;
}

function nbRow(it){
  var r=nb.rows[it.id],kind=nbKind(it.snr);
  if(!r){
    r=nb.rows[it.id]={li:nbAdd(null,"li")};
    r.b=nbAdd(r.li,"button",{type:"button","class":"nb-row"});
    r.icon=nbAdd(r.b,"span");
    r.name=nbAdd(r.b,"bdi");
    r.snr=nbAdd(r.b,"span",{"class":"nb-snr"});
    r.facts=nbAdd(r.b,"span",{"class":"nb-facts"});
    r.b.addEventListener("click",function(){nbSelect(nb.sel===it.id?null:it.id)});
  }
  if(r.kind!==kind){r.kind=kind;r.icon.textContent="";nbIcon(r.icon,kind)}
  nbText(r.name,it.name||it.key);
  nbText(r.snr,it.snr+" dB");
  nbText(r.facts,[it.name?it.key:"",nbWhere(it),nbAge(it.age)].filter(Boolean).join(" · "));
  var on=String(it.id===nb.sel);
  if(r.b.getAttribute("aria-pressed")!==on)r.b.setAttribute("aria-pressed",on);
  return r.li;
}
function nbList(items){
  var list=$("#nb-list"),keep={};
  items.forEach(function(it){keep[it.id]=1});
  for(var id in nb.rows)if(!keep[id]){list.removeChild(nb.rows[id].li);delete nb.rows[id]}
  // No row moves while one is selected or has the focus, or it could jump out of
  // view. Safari gives a tapped button no focus. New ones come at the end.
  var hold=nb.rows[nb.sel]||list.contains(document.activeElement);
  items.forEach(function(it,i){
    var li=nbRow(it);
    if(hold?!li.parentNode:list.children[i]!==li)list.insertBefore(li,!hold&&list.children[i]||null);
  });
}
function nbRender(data){
  var p=nbPlace(data);
  nb.data=data;
  nbText($("#nb-about"),"Repeaters this node heard directly. The node remembers the last "+data.max+" until it restarts.");
  nbInfo(p.items.length?"":"No neighbours heard yet.");
  nbMap(p);nbList(p.items);
}
function nbSelect(id){nb.sel=id;if(nb.data)nbRender(nb.data)}

// As with the statistics, the next request waits for the answer to this one.
function nbPoll(){
  clearTimeout(nb.timer);
  if(!nb.on||nb.busy||document.hidden)return;
  var visit=nb.visit,wait=10000;
  function wanted(){return nb.on&&visit===nb.visit&&!document.hidden}
  nb.busy=true;
  if(!nb.data)nbInfo("Collecting…");
  api("/api/neighbours",{timeout:5000,wanted:wanted}).then(function(d){
    if(!wanted())return;
    if(d.state!=="pending")return nbRender(d);
    wait=1000;
  }).catch(function(){
    if(wanted())nbInfo("No answer from the node. Trying again.");
  }).then(function(){
    nb.busy=false;
    if(nb.on&&!document.hidden)nb.timer=setTimeout(nbPoll,visit===nb.visit?wait:0);
  });
}
function nbStart(){nb.on=true;nbPoll()}
function nbStop(){nb.on=false;clearTimeout(nb.timer)}
function nbResume(){if(!$("#t-neighbours").classList.contains("hide"))nbStart()}
// After signing out nothing may stay behind; an answer still on its way is dropped.
function nbClear(){
  nbStop();
  nb.visit++;nb.sel=nb.data=null;nb.drawn="";nb.rows={};
  ["about","info","map","list"].forEach(function(id){$("#nb-"+id).textContent=""});
}
$("#nb-list").addEventListener("focusout",function(ev){
  // Later, so that the row under a mouse button does not move before its click
  if(!this.contains(ev.relatedTarget))setTimeout(function(){if(nb.data)nbRender(nb.data)},300);
});
document.addEventListener("visibilitychange",function(){if(document.hidden)clearTimeout(nb.timer);else nbPoll()});
