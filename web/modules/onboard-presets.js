import {ONBOARD_BOARDS} from './onboard-boards.js';
export const ONBOARD_PROFILE_FIELDS={audio:'audioProfiles',audioIn:'audioInProfiles',display:'displayProfiles',sensor:'sensors',input:'inputs',control:'controls',storage:'storage',communication:'communication',expansion:'expansions',power:'power'};
// Only boards opting into this contract use the generic preset path. Existing
// specialized board migrations retain their current behavior.
export function applyOnboardPreset(settings,boardId,{selecting=false}={}){
 const board=ONBOARD_BOARDS[boardId];if(!board?.presetDefaults)return settings;
 settings.ui ||= {};settings.ui.peripheralProfiles ||= {};settings.ui.peripheralHelperBindings ||= {};
 if(selecting)for(const [section,defaults] of Object.entries(board.defaults||{}))settings[section]={...settings[section],...structuredClone(defaults)};
 const profiles=settings.ui.peripheralProfiles,helpers=settings.ui.peripheralHelperBindings;
 for(const [group,profile] of Object.entries(board.builtinProfiles||{})){
  const field=ONBOARD_PROFILE_FIELDS[group];if(!field)continue;
  const old=Array.isArray(profiles[field])?profiles[field]:[];
  if(old[0]&&old[0]!=='none'&&old[0]!==profile){
   profiles[field]=[profile,...old];
   const slots=Object.entries(helpers).filter(([key])=>key.startsWith(group+':')&&/^\d+$/.test(key.split(':')[1])).sort((a,b)=>Number(b[0].split(':')[1])-Number(a[0].split(':')[1]));
   for(const [key,value] of slots)helpers[group+':'+(Number(key.split(':')[1])+1)]=structuredClone(value);
   delete helpers[group+':0'];
   const ids=settings.ui.logicPeripheralIds?.[group];if(Array.isArray(ids))ids.unshift('');
   for(const node of settings.windowsLogic?.nodes||[])if(node.peripheral?.group===group){
    const next=(node.binding?.index||0)+1;node.binding={...node.binding,index:next};
    const prefix={audio:'audio-out',audioIn:'audio-in'}[group]||group;node.peripheral.slotId=prefix+'-'+next;
   }
  }else profiles[field]=[profile,...old.slice(1)];
  const slot=helpers[group+':0'] ||= {};
  for(const [signal,value] of Object.entries(board.bindings?.[group+':'+profile]||{})){
   if(signal.startsWith('LED_DEFAULT_')){if(selecting||slot[signal]===undefined)slot[signal]=value;}
   else slot[signal]=value;
  }
 }
 return settings;
}
