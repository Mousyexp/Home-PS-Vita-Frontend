const fs=require('fs'),{createCanvas,loadImage,GlobalFonts}=require('../build-tests/node_modules/@napi-rs/canvas');
GlobalFonts.registerFromPath('assets/fonts/ui_bold.ttf','Home');
function box(g,x,y,w,h,t,r=0){g.fillStyle=t;g.beginPath();g.roundRect(x,y,w,h,r);g.fill()}
function scene(){
 const c=createCanvas(256,224),g=c.getContext('2d');
 const grad=g.createLinearGradient(0,0,0,180);
 grad.addColorStop(0,'#262361');grad.addColorStop(.55,'#ac6092');grad.addColorStop(1,'#ffb760');
 box(g,0,0,256,224,grad);
 for(let i=0;i<42;i++)box(g,(i*59)%256,(i*37)%85,1,1,'#ffeabd');
 for(let i=-29;i<=29;i++)if(i<4||i%4) {
 const d=Math.round(Math.sqrt(29*29-i*i));box(g,171-d,95+i,2*d,1,'#ffe7a7')}
 for(let j=0;j<3;j++)for(let x=0;x<256;x+=2){
 let h=Math.round(115+18*j+12*Math.sin(x*.056+j)+17*Math.cos(x*.023+j));
 box(g,x,h,2,224-h,['#985489','#673b79','#392759'][j]);
 }
 for(let x=0;x<256;x+=6){
 const y=159+Math.floor(Math.sin(x*.051)*6);
 box(g,x,y,6,224-y,'#191c39');
 for(let k=0;k<4;k++)box(g,x-4+k,y-4*k,14-k*3,5,'#191c39')
 }
 box(g,0,168,256,56,'#243862');
 for(let i=0;i<128;i++){const y=i*19%56;box(g,(i*71)%256,168+y,3+i%15,1,i%4?'#435083':'#af6588')}
 for(let i=0;i<14;i++)box(g,159+Math.floor(7*Math.sin(i)),170+3*i,20-i,1,'#f49e87');
 box(g,0,200,95,24,'#17192e');box(g,0,199,97,3,'#63517a');
 for(let i=0;i<4;i++){box(g,22+i*12,181-i*5,12,22+i*5,'#161931');box(g,21+i*12,180-i*5,14,2,'#bb7192')}
 box(g,64,134,11,65,'#19172e');box(g,61,139,17,10,'#ffc079');box(g,59,137,21,3,'#18182a');box(g,59,149,21,3,'#18182a');box(g,66,131,7,6,'#18182a');
 return c;
}
(async()=>{
const art=scene();
const systems=[['gb','Game Boy',480,432],['gbc','Game Boy Color',480,432],['gba','Game Boy Advance',720,480],['nes','NES',512,480],['snes','SNES',512,448],['genesis','Mega Drive',640,448],['mastersystem','Master System',512,384],['gamegear','Game Gear',480,432]];
for(const fit of [false,true]){
const sheet=createCanvas(1456,1850),s=sheet.getContext('2d');box(s,0,0,1456,1850,'#11131e');
for(let [i,[id,label,w,h]] of systems.entries()){
 const tex=await loadImage('assets/bezels/'+id+'.png');
 if(tex.width!==480||tex.height!==544)throw Error(id);
 const c=createCanvas(960,544),g=c.getContext('2d');
 if(fit){w=id==='gba'?816:['gb','gbc','gamegear'].includes(id)?604:725;h=544}
 const a=(960-w)/2,b=(544-h)/2;
 g.drawImage(tex,0,0,236,544,0,0,236,544);g.drawImage(tex,236,0,8,544,236,0,488,544);g.drawImage(tex,244,0,236,544,724,0,236,544);
 box(g,a-8,b-8,w+16,h+16,'#ffffff29',7);box(g,a-7,b-7,w+14,h+14,'#0c0c12',6);
 g.imageSmoothingEnabled=false;g.drawImage(art,a,b,w,h);
 const x=22+(i%2)*716,y=20+Math.floor(i/2)*458;
 s.font='bold 22px Home';s.fillStyle='#eeeef8';s.fillText(label,x,y+24);s.drawImage(c,x,y+40,696,394.4)
}
fs.writeFileSync('../Home-071-'+(fit?'fit':'integer')+'.png',sheet.toBuffer('image/png'));
const small=createCanvas(728,925);small.getContext('2d').drawImage(sheet,0,0,728,925);fs.writeFileSync('build-tests/check'+Number(fit)+'.png',small.toBuffer('image/png'));
}
})();

