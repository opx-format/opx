import * as T from "three";
import {OrbitControls} from "three/examples/jsm/controls/OrbitControls.js";
import {check, openDocSys, type Project} from "../core/docsys";
import type {OpxDataset} from "../core/opxTypes";
import type {ViewerLayout} from "./layout";

function add<K extends keyof HTMLElementTagNameMap>(parent:HTMLElement,tag:K,text="") {
  const element=document.createElement(tag);
  element.textContent=text;
  if(tag==="button")element.className="button";
  parent.append(element);
  return element;
}

function vector(values:number[]) {
  check(Array.isArray(values) && values.length===3 && values.every(Number.isFinite),"invalid coordinates");
  return new T.Vector3().fromArray(values);
}

export function triangleOwner(ranges:[number,string][],face:number) {
  let lo=0, hi=ranges.length;
  while(lo<hi) {
    const mid=Math.floor((lo+hi)/2);
    if(ranges[mid][0]<=face) lo=mid+1;
    else hi=mid;
  }
  return ranges[lo-1]?.[1];
}

export async function showProject(layout:ViewerLayout,dataset:OpxDataset,signal:AbortSignal,
                                  status:(text:string)=>void) {
  const project=await openDocSys(dataset,signal);
  signal.throwIfAborted();
  const {state,manifest}=project;
  const renderer=new T.WebGLRenderer({antialias:true});
  const canvas=renderer.domElement;
  canvas.className="viewer-canvas docsys-canvas";
  const scene=new T.Scene();
  scene.background=new T.Color(0x121921);
  const camera=new T.PerspectiveCamera(60,1,.005,5000);
  camera.up.set(0,0,1);
  const controls=new OrbitControls(camera,canvas);
  const panel=document.createElement("section");
  panel.className="panel docsys-panel";
  layout.datasetInfo.before(panel);
  layout.root.classList.add("docsys-open");
  layout.viewport.append(canvas);
  const origin=new T.Vector3();
  const textures=new Set<T.Texture>();
  const materials=new Set<T.Material>();
  const draw=()=>{if(!signal.aborted)renderer.render(scene,camera);};
  const resize=new ResizeObserver(()=>{
    const {clientWidth:w,clientHeight:h}=layout.viewport;
    if(w && h) {
      renderer.setSize(w,h,false);
      camera.aspect=w/h;
      camera.updateProjectionMatrix();
      draw();
    }
  });
  resize.observe(layout.viewport);
  controls.addEventListener("change",draw);
  signal.addEventListener("abort",()=>{
    resize.disconnect();
    controls.dispose();
    scene.traverse(o=>{if(o instanceof T.Mesh || o instanceof T.Points)o.geometry.dispose();});
    materials.forEach(m=>m.dispose());
    textures.forEach(t=>{t.image.close();t.dispose();});
    renderer.dispose();
    canvas.remove();
    panel.remove();
    layout.root.classList.remove("docsys-open");
    void project.close();
  },{once:true});
  let geometryBytes = 0;
  function reserve(bytes:number) {
    geometryBytes += bytes;
    check(Number.isSafeInteger(bytes) && bytes >= 0 && geometryBytes <= 2 ** 31,
      "project geometry exceeds the 2 GiB viewer limit");
  }
  function material<M extends T.Material>(m:M) { materials.add(m);return m; }
  async function texture(name:string) {
    const data=await project.bytes(name);
    const bitmap=await createImageBitmap(new Blob([data.slice().buffer]),{imageOrientation:"flipY"});
    if(signal.aborted) {bitmap.close();signal.throwIfAborted();}
    const map=new T.Texture(bitmap);
    textures.add(map);
    map.colorSpace=T.SRGBColorSpace;
    map.wrapS=map.wrapT=T.RepeatWrapping;
    map.needsUpdate=true;
    return map;
  }
  function layer(name:string,position:number[]) {
    const group=new T.Group();
    group.position.copy(vector(position).sub(origin));
    scene.add(group);
    const label=add(panel,"label");
    const toggle=add(label,"input");
    toggle.type="checkbox";
    toggle.checked=true;
    label.append(" "+name);
    group.userData.toggle=toggle;
    toggle.onchange=()=>{group.visible=toggle.checked;draw();};
    return group;
  }
  add(panel,"h2","DocSys · "+project.generation);
  const summary=add(panel,"p");
  summary.dataset.testid="docsys-counts";
  const home=add(panel,"button","Fit project");
  const views=add(panel,"div");
  const details=add(panel,"div");
  const sun=new T.DirectionalLight(0xffffff,2);
  sun.position.set(1,-2,3);
  scene.add(sun,new T.HemisphereLight(0xffffff,0x999999,1.8));
  let total=0;
  let meshes=0;
  let table:any, index:any;
  const sources=new Set<string>();
  const clouds=new Map<string,T.Group>();
  for(const source of manifest.sources) {
    const id=source.id;
    check(/^[a-z0-9_-]+$/.test(id) && !sources.has(id),"invalid source ID");
    sources.add(id);
    const base="cache/"+id+"/";
    const cache=await project.json(base+"manifest.json");
    check(cache.cacheVersion===3 && Array.isArray(cache.tiles) && cache.tiles.length,"missing original tiles");
    if(source.edited) check(id.startsWith("edit-") && cache.edited && !cache.images.length,"invalid edited cloud");
    else check(source.source==="sources/"+id+".e57" && project.entries.get(source.source)?.uncompressedSize===source.size,"missing E57");
    if(sources.size===1)origin.copy(vector(cache.origin));
    const cloud=layer(cache.name || id,cache.origin);
    clouds.set(id,cloud);
    const points=material(new T.PointsMaterial({vertexColors:true,size:2,sizeAttenuation:false}));
    // Stored RGB bytes are already sRGB. Avoid a second transfer function.
    points.onBeforeCompile=shader=>{
      shader.fragmentShader=shader.fragmentShader.replace("#include <colorspace_fragment>","");
    };
    const keys=new Set<string>();
    let count=0;
    for(const tile of cache.tiles) {
      check(/^[a-zA-Z0-9_-]+$/.test(tile.key) && !keys.has(tile.key) &&
        Number.isSafeInteger(tile.count) && tile.count>0,"invalid tile");
      keys.add(tile.key);
      const name=base+"tiles/"+tile.key+".bin";
      check(project.entries.get(name)?.uncompressedSize===16*tile.count,"invalid tile size");
      reserve(15*tile.count);
      const data=await project.bytes(name,256*2**20);
      const floats=new Float32Array(data.buffer,data.byteOffset,data.byteLength/4);
      const xyz=new Float32Array(tile.count*3),rgb=new Uint8Array(tile.count*3);
      for(let i=0;i<tile.count;i++) {
        for(let k=0;k<3;k++) {
          xyz[3*i+k]=floats[4*i+k];
          rgb[3*i+k]=data[16*i+12+k];
        }
      }
      check(xyz.every(Number.isFinite),"invalid point coordinate");
      const geometry=new T.BufferGeometry();
      geometry.setAttribute("position",new T.BufferAttribute(xyz,3));
      geometry.setAttribute("color",new T.BufferAttribute(rgb,3,true));
      cloud.add(new T.Points(geometry,points));
      count+=tile.count;
      status("Loading "+(total+count).toLocaleString()+" RGB points");
    }
    check(count===cache.validPoints,"point count mismatch");
    total+=count;
    if(cache.images?.length) panoramaMenu(panel,project,source.source,cache,signal);
  }
  const model=state.revitModel;
  const selectable:T.Mesh[]=[];
  if(model) {
    const base="revit/"+model.token+"/";
    status("Loading Revit geometry…");
    const data=await project.json(base+"model.json",512*2**20);
    check(data.version===1 || data.version===2,"unknown model version");
    if(!sources.size)origin.copy(vector(model.origin ?? data.origin));
    const group=layer(data.document || "Revit",model.origin ?? data.origin);
    group.quaternion.fromArray(model.quaternion ?? [0,0,0,1]);
    group.scale.copy(vector(model.scale ?? [1,1,1]));
    if(data.elementsFile==="elements.json")table=await project.json(base+"elements.json",256*2**20);
    if(model.ifc) {
      const digest=model.ifc.index;
      check(table && /^[0-9a-f]{64}$/.test(digest) && /^[0-9a-f]{64}$/.test(model.ifc.sha256) &&
        project.entries.has(base+"source-"+model.ifc.sha256+".ifc"),"missing IFC source");
      const bytes=await project.bytes(base+"ifc-"+digest+".json",256*2**20);
      const hash=await crypto.subtle.digest("SHA-256",bytes.slice().buffer);
      signal.throwIfAborted();
      check(Array.from(new Uint8Array(hash),v=>v.toString(16).padStart(2,"0")).join("")===digest,"IFC index hash mismatch");
      index=JSON.parse(new TextDecoder().decode(bytes));
    }
    const palette:T.MeshStandardMaterial[]=[];
    for(const mat of data.materials ?? []) {
      const map=mat.texture?await texture(base+mat.texture):null;
      if(map) {
        map.repeat.fromArray(mat.repeat ?? [1,1]);
        map.offset.fromArray(mat.offset ?? [0,0]);
        map.rotation=mat.rotation ?? 0;
      }
      const color=new T.Color().fromArray(mat.color).convertSRGBToLinear();
      palette.push(material(new T.MeshStandardMaterial({color,map,side:T.DoubleSide,
        opacity:mat.opacity??1,transparent:mat.opacity<1})));
    }
    const fallback=material(new T.MeshStandardMaterial({side:T.DoubleSide}));
    let offset=0;
    let binary:Uint8Array|undefined;
    if(data.version===2) {
      check(data.geometryFile==="geometry.bin" && Number.isSafeInteger(data.geometryBytes) &&
        data.geometryBytes>0 && data.geometryBytes<=2**30 &&
        project.entries.get(base+"geometry.bin")?.uncompressedSize===data.geometryBytes,"bad geometry extent");
      reserve(data.geometryBytes);
      binary=await project.bytes(base+"geometry.bin",2**30);
    }
    for(const mesh of data.meshes) {
      let positions:Float32Array, normals:Float32Array, uv:Float32Array, indices:Uint32Array;
      if(binary) {
        const {positionsCount:p,normalCount:n,uvCount:u,indexCount:i}=mesh;
        check(mesh.offset===offset &&
          [p,n,u,i].every(v=>Number.isSafeInteger(v)&&v>=0) && (!n||n===p) && (!u||u===p/3*2),"invalid mesh layout");
        const size=4*(p+n+u+i);
        check(offset+size<=binary.length,"oversized mesh");
        const chunk=binary.subarray(offset,offset+size);
        positions=new Float32Array(chunk.buffer,chunk.byteOffset,p);
        normals=new Float32Array(chunk.buffer,chunk.byteOffset+p*4,n);
        uv=new Float32Array(chunk.buffer,chunk.byteOffset+(p+n)*4,u);
        indices=new Uint32Array(chunk.buffer,chunk.byteOffset+(p+n+u)*4,i);
        offset+=size;
      } else {
        positions=new Float32Array(mesh.positions);
        normals=new Float32Array(mesh.normals??[]);
        uv=new Float32Array(mesh.uv??[]);
        indices=new Uint32Array(mesh.indices);
        reserve(positions.byteLength+normals.byteLength+uv.byteLength+indices.byteLength);
      }
      const geometry=makeGeometry(positions,indices,uv);
      if(normals.length===positions.length)geometry.setAttribute("normal",new T.BufferAttribute(normals,3));
      else geometry.computeVertexNormals();
      const object=new T.Mesh(geometry,palette[mesh.material]??fallback);
      const ranges=mesh.owners??[];
      let previous=-1;
      for(const [first,key] of ranges) {
        check(Number.isInteger(first) && first>previous && (previous>=0||first===0) &&
          first<indices.length/3 && (!key||Object.hasOwn(table?.elements??{},key)),"invalid owner range");
        previous=first;
      }
      object.userData.owners=ranges;
      group.add(object);
      selectable.push(object);
      meshes+=indices.length/3;
    }
    if(binary)check(offset===binary.length,"unclaimed geometry bytes");
  }
  const surface=state.surfaceMesh;
  if(surface) {
    const doc=await project.json("surface/project.json");
    const asset=doc.assets.find((item:any)=>item.id===surface.asset && item.kind==="mesh");
    check(asset && typeof asset.id==="string" && !asset.id.includes("/"),"missing Surface mesh");
    let base="surface/assets/"+asset.id+"/";
    let parts=asset.parts?.length?asset.parts:asset.previewParts;
    if(asset.meshLod) {
      const lod=await project.json(base+asset.meshLod);
      base+=asset.meshLod.slice(0,asset.meshLod.lastIndexOf("/")+1);
      parts=lod.base.map((part:{key:string;texture?:string})=>{
        const levels=part.texture?lod.textures[part.texture]:null;
        check(!part.texture || levels?.length,"missing Surface atlas");
        return {key:part.key,uv:true,texture:levels?.[0]?.file,colors:!part.texture};
      });
    }
    check(parts?.length,"Surface asset requires a parts representation");
    if(!sources.size&&!model)origin.copy(vector(surface.translation));
    const group=layer(asset.name||"Surface",surface.translation);
    check(typeof surface.visible==="boolean" && surface.scale.every((x:number)=>x!==0) &&
      surface.quaternion.length===4 && Math.abs(Math.hypot(...surface.quaternion)-1)<1e-5,"invalid Surface pose");
    group.visible=surface.visible;
    group.userData.toggle.checked=group.visible;
    group.quaternion.fromArray(surface.quaternion);
    group.scale.copy(vector(surface.scale));
    for(const part of parts) {
      const stem=base+part.key;
      const p=await project.bytes(stem+".bin"),i=await project.bytes(stem+"-index.bin");
      const u=part.uv?await project.bytes(stem+"-uv.bin"):null;
      reserve(p.length+i.length+(u?.length??0));
      const geo=makeGeometry(new Float32Array(p.buffer,p.byteOffset,p.length/4),
        new Uint32Array(i.buffer,i.byteOffset,i.length/4),u?new Float32Array(u.buffer,u.byteOffset,u.length/4):new Float32Array());
      const map=part.texture?await texture(base+part.texture):null;
      if(part.colors&&!map) {
        const colors=await project.bytes(stem+"-colors.bin");
        check(colors.length===p.length/4,"invalid Surface color count");
        geo.setAttribute("color",new T.BufferAttribute(colors,3,true));
      }
      const object=new T.Mesh(geo,material(new T.MeshBasicMaterial({map,side:T.DoubleSide,vertexColors:!!geo.getAttribute("color")})));
      if(part.displayOrigin)object.position.copy(vector(part.displayOrigin));
      group.add(object);
      meshes+=i.length/12;
    }
    if(asset.meshLod)add(panel,"p","Surface · base mesh");
  }
  check(total||meshes,"no drawable geometry");
  summary.textContent=total.toLocaleString()+" RGB points · "+meshes.toLocaleString()+" triangles";
  const box=new T.Box3().setFromObject(scene);
  const center=box.getCenter(new T.Vector3());
  const radius=Math.max(1,box.getSize(new T.Vector3()).length()/2);
  function fit() {
    controls.target.copy(center);
    camera.position.copy(center).addScaledVector(new T.Vector3(1,-1,.75).normalize(),radius*2.4);
    camera.far=Math.max(5000,10*radius);
    camera.updateProjectionMatrix();
    controls.update();draw();
  }
  home.onclick=fit;
  fit();
  function view(c:any) {
    if(!c?.position||!c.target)return;
    camera.position.copy(vector(c.position).sub(origin));
    controls.target.copy(vector(c.target).sub(origin));
    camera.fov=Math.max(10,Math.min(120,c.fov??60));
    camera.updateProjectionMatrix();
    controls.update();draw();
  }
  if(state.camera && state.mode!=="pano")view(state.camera);
  for(const saved of state.savedViews??[]) {
    add(views,"button",saved.name||"Saved view").onclick=()=>{
      if(Array.isArray(saved.visibleProjects)) {
        for(const [id,group] of clouds) {
          group.visible=saved.visibleProjects.includes(id);
          group.userData.toggle.checked=group.visible;
        }
      }
      view(saved.camera??saved.view?.camera);
    };
  }
  for(const point of state.reviewPoints??[]) {
    const pos=vector(point.position).sub(origin);
    const marker=new T.Mesh(new T.SphereGeometry(Math.min(.05,radius*.006),16,10),
      material(new T.MeshBasicMaterial({color:0xffae38,depthTest:false})));
    marker.position.copy(pos);marker.renderOrder=10;scene.add(marker);
    add(views,"button",point.name||"Review point").onclick=()=>{
      controls.target.copy(pos);
      camera.position.copy(pos).add(new T.Vector3(1,-1,.6));
      controls.update();draw();
      details.textContent=point.note||"";
    };
  }
  for(const key of ["measurements","sectionWorkspace","analysisRecipe","inspectionCases"]) {
    if(!state[key]||!Object.keys(state[key]).length)continue;
    const block=add(panel,"details");
    add(block,"summary",key);
    add(block,"pre",JSON.stringify(state[key],null,2));
  }
  if(table) {
    details.textContent="Click a model component to inspect properties.";
    let down:PointerEvent|undefined;
    canvas.addEventListener("pointerdown",e=>{down=e;});
    canvas.addEventListener("pointerup",e=>{
      if(!down||e.button!==0||Math.hypot(e.clientX-down.clientX,e.clientY-down.clientY)>4)return;
      const r=canvas.getBoundingClientRect();
      const ray=new T.Raycaster();
      ray.setFromCamera(new T.Vector2((e.clientX-r.left)/r.width*2-1,1-(e.clientY-r.top)/r.height*2),camera);
      const hit=ray.intersectObjects(selectable.filter(o=>o.parent?.visible),false)[0];
      const key=hit && triangleOwner(hit.object.userData.owners,hit.faceIndex!);
      details.replaceChildren();
      if(!key){details.textContent="No component selected";return;}
      const row=table.elements[key],type=table.types[row.typeKey],obj=index?.objects[key];
      add(details,"h3",row.category+" · "+row.name);
      add(details,"p",row.elementId+" · "+row.uniqueId);
      if(type)add(details,"p",[type.family,type.name].filter(Boolean).join(" / "));
      add(details,"p",obj?[obj.ifcClass,obj.globalId,obj.storey].join(" · "):"No IFC link");
      for(const [title,params] of [["Instance",row.parameters],["Type",type?.parameters]]) {
        const section=add(details,"details");
        add(section,"summary",title);
        for(const p of params??[])add(section,"div",p.name+" · "+(p.display || (p.raw ?? "—")));
      }
      for(const [scope,id] of obj?.groups??[]) {
        const def=index.definitions[id];
        const section=add(details,"details");
        add(section,"summary","IFC · "+scope+" · "+def.name);
        add(section,"pre",JSON.stringify(def.values,null,2));
      }
    });
  }
  signal.throwIfAborted();
  signal.throwIfAborted();
  draw();
  status("Loaded "+dataset.fileName+" DocSys project.");
}

function makeGeometry(xyz:Float32Array,indices:Uint32Array,uv:Float32Array) {
  check(xyz.length>=9 && xyz.length%3===0 && xyz.every(Number.isFinite) &&
    indices.length>0 && indices.length%3===0 && indices.every(i=>i<xyz.length/3) &&
    (!uv.length||uv.length===xyz.length/3*2),"invalid mesh buffers");
  const geometry=new T.BufferGeometry();
  geometry.setAttribute("position",new T.BufferAttribute(xyz,3));
  geometry.setIndex(new T.BufferAttribute(indices,1));
  if(uv.length)geometry.setAttribute("uv",new T.BufferAttribute(uv,2));
  return geometry;
}

function panoramaMenu(panel:HTMLElement,project:Project,source:string,cache:any,signal:AbortSignal) {
  const select=add(panel,"select");
  add(select,"option","Station panoramas");
  for(const im of cache.images)add(select,"option",im.name||String(im.id));
  const image=add(panel,"img");
  let url="",revision=0;
  signal.addEventListener("abort",()=>URL.revokeObjectURL(url),{once:true});
  select.onchange=async()=>{
    const current=++revision;
    const im=cache.images[select.selectedIndex-1];
    URL.revokeObjectURL(url);image.removeAttribute("src");
    if(!im)return;
    try {
      const page=cache.pageSize;
      check(Number.isInteger(page)&&page>=64&&im.blobLength>0&&im.blobLength<48*2**20,"invalid E57 image");
      const size=im.blobLength+16;
      const offset=im.blobOffset;
      const end=offset+size+4*Math.ceil((size+offset%page)/(page-4));
      const raw=await project.slice(source,offset,Math.min(end,project.entries.get(source)!.uncompressedSize)-offset);
      const data=new Uint8Array(size);
      let written=0;
      for(let i=0;i<raw.length && written<size;i++)if((offset+i)%page<page-4)data[written++]=raw[i];
      check(written===size,"truncated panorama");
      if(signal.aborted||revision!==current)return;
      url=URL.createObjectURL(new Blob([data.subarray(16)],{type:im.ext==="png"?"image/png":"image/jpeg"}));
      image.src=url;
    } catch(error) {if(current===revision)image.alt=String(error);}
  };
}
