const fs=require('fs'),{createCanvas,loadImage}=require('../build-tests/node_modules/@napi-rs/canvas');
(async()=>{
fs.mkdirSync("assets/borders",{recursive:true});
for(let id of "psvita psp psx gba gbc gb snes nes n64 genesis nds n3ds dreamcast pico8 ports mastersystem gamegear".split(" ")){
 const im=await loadImage("build-assets/assets/borders/"+id+".png");
 let c=createCanvas(160,160),g=c.getContext("2d");
 g.drawImage(im,0,0,160,160);fs.writeFileSync("assets/borders/"+id+".png",c.toBuffer("image/png"));
 if(!["gba","gbc","gb","snes","nes","genesis","mastersystem","gamegear"].includes(id))continue;
 c=createCanvas(480,544);g=c.getContext("2d");
 let bg=g.createLinearGradient(0,0,0,544);bg.addColorStop(0,"#202136");bg.addColorStop(1,"#0e0e19");g.fillStyle=bg;g.fillRect(0,0,480,544);
 for(let side of [0,1]){
  g.save();if(side){g.translate(480,0);g.scale(-1,1)}
  g.beginPath();g.rect(0,0,240,544);g.clip();
  
  if(side){g.translate(480,0);g.scale(-1,1)}
  g.drawImage(im,0,0,1024,1024,6,9,468,526);
  g.restore();
 }
 fs.writeFileSync("assets/bezels/"+id+".png",c.toBuffer("image/png"));
}
})().catch(e=>{console.error(e);process.exitCode=1});
