// Loaded into the script engine only for duels with three or four teams (field::set_team_count).
// Card scripts write "the opponent" as 1 - tp. With several opponents that number stands for all of
// them, so functions that act on one player are repeated for each opposing team.
R"lua(
local LOCATION_HAND,LOCATION_MZONE,LOCATION_FZONE,LOCATION_PZONE=0x2,0x4,0x100,0x200
local function is_set(p) return math.type(p)=="integer" and p<=-7 and p>=-10 end
local function teams_in(p) return {Duel.GetOpposingTeams(1-p)} end
local function swapped(args,p,team)
	local res={n=args.n}
	for i=1,args.n do
		if rawequal(args[i],p) then res[i]=team else res[i]=args[i] end
	end
	return table.unpack(res,1,res.n)
end
local combine={
	sum=function(a,b) return (tonumber(a) or 0)+(tonumber(b) or 0) end,
	max=function(a,b) if not a then return b end if not b then return a end return math.max(a,b) end,
	any=function(a,b) return a or b end,
	group=function(a,b)
		if not a then return b end
		if b then local g=Group.CreateGroup() g:Merge(a) g:Merge(b) return g end
		return a
	end,
	last=function(a,b) return b end,
}
-- Repeats a function for every team in the set given as argument number `idx`
local function each(lib,idx,how,names)
	local join=combine[how]
	for _,name in ipairs(names) do
		local orig=lib[name]
		lib[name]=function(...)
			local p=select(idx,...)
			if not is_set(p) then return orig(...) end
			local args,res=table.pack(...),nil
			for i,team in ipairs(teams_in(p)) do
				local r=orig(swapped(args,p,team))
				if i==1 then res=r else res=join(res,r) end
			end
			return res
		end
	end
end
each(Duel,1,"sum",{"Damage","Recover","Draw","DiscardHand","DiscardDeck"})
each(Duel,1,"group",{"ConfirmDecktop","ConfirmExtratop","GetDecktopGroup","GetDeckbottomGroup","GetExtraTopGroup"})
each(Duel,1,"last",{"PayLPCost","ShuffleHand","ShuffleDeck","ShuffleExtra","SkipPhase","SwapDeckAndGrave","TagSwap",
	"RegisterFlagEffect","ResetFlagEffect","SetFlagEffectLabel"})
each(Duel,2,"last",{"SortDecktop","SortDeckbottom"})
each(Duel,1,"any",{"CheckLPCost","CheckLocation","GetFieldCard","IsPlayerAffectedByEffect","GetPlayerEffect","GetChainMaterial",
	"GetFlagEffectLabel","IsPlayerCanDraw","IsPlayerCanDiscardDeck","IsPlayerCanDiscardDeckAsCost","IsPlayerCanSummon",
	"CanPlayerSetMonster","CanPlayerSetSpellTrap","IsPlayerCanSpecialSummon","IsPlayerCanFlipSummon",
	"IsPlayerCanSpecialSummonMonster","IsPlayerCanSpecialSummonCount","IsPlayerCanRelease","IsPlayerCanRemove",
	"IsPlayerCanSendtoHand","IsPlayerCanSendtoGrave","IsPlayerCanSendtoDeck","IsPlayerCanAdditionalSummon"})
each(Duel,1,"max",{"GetFlagEffect","GetTurnCount","GetDrawCount","GetBattleDamage","GetActivityCount","GetBattledCount","GetStartingHand"})
each(Duel,2,"max",{"GetCustomActivityCount"})
each(Card,8,"any",{"IsCanBeSpecialSummoned"})

-- Two results: how many zones, and which
for _,name in ipairs{"GetLocationCount","GetMZoneCount","GetLocationCountFromEx","GetUsableMZoneCount"} do
	local orig=Duel[name]
	Duel[name]=function(...)
		local p=...
		if not is_set(p) then return orig(...) end
		local args,best,zones=table.pack(...),nil,nil
		for _,team in ipairs(teams_in(p)) do
			local ct,flag=orig(swapped(args,p,team))
			if ct and (not best or ct>best) then best,zones=ct,flag end
		end
		return best or 0,zones
	end
end

-- Battle damage only exists for the team in the battle
local change_damage=Duel.ChangeBattleDamage
Duel.ChangeBattleDamage=function(p,...)
	if not is_set(p) then return change_damage(p,...) end
	for _,team in ipairs(teams_in(p)) do
		if Duel.GetBattleDamage(team)>0 then return change_damage(team,...) end
	end
	return change_damage(p,...)
end

-- LP: "halve it" and "lose X" are written as SetLP(p,GetLP(p)/2) and SetLP(p,GetLP(p)-X)
local get_lp,set_lp,read_lp=Duel.GetLP,Duel.SetLP,nil
Duel.GetLP=function(p,...)
	if not is_set(p) then return get_lp(p,...) end
	local most=0
	for _,team in ipairs(teams_in(p)) do most=math.max(most,get_lp(team)) end
	read_lp=most
	return most
end
Duel.SetLP=function(p,lp,...)
	if not is_set(p) then return set_lp(p,lp,...) end
	local before=read_lp
	read_lp=nil
	for _,team in ipairs(teams_in(p)) do
		local new=lp
		if before and (lp==before//2 or lp==(before+1)//2 or lp==before/2) then new=(get_lp(team)+(lp*2>before and 1 or 0))//2
		elseif before and lp~=before and lp%100==before%100 and lp>0 then new=get_lp(team)+lp-before end
		set_lp(team,math.max(0,new),...)
	end
end

-- "Your opponent chooses": each opposing team chooses among its own cards; if the choice is among
-- the user's cards, one opposing team chooses
local select_matching=Duel.SelectMatchingCard
Duel.SelectMatchingCard=function(...)
	local sel,_,self,_,loc2=...
	if not is_set(sel) or not rawequal(sel,self) or loc2~=0 then return select_matching(...) end
	local args,res=table.pack(...),nil
	for _,team in ipairs(teams_in(sel)) do res=combine.group(res,select_matching(swapped(args,sel,team))) end
	return res or Group.CreateGroup()
end
-- The cards of a group by controlling team; nil unless there are several, all of them opposing
local function by_team(g,p)
	local parts,order={},{}
	local tc=g:GetFirst()
	while tc do
		local team=tc:GetControler()
		if not (team==p) then return nil end
		if not parts[team] then parts[team]=Group.CreateGroup() end
		parts[team]:AddCard(tc)
		tc=g:GetNext()
	end
	for _,team in ipairs(teams_in(p)) do
		if parts[team] then order[#order+1]=team end
	end
	if #order<2 then return nil end
	return order,parts
end
for _,name in ipairs{"Select","FilterSelect"} do
	local orig=Group[name]
	Group[name]=function(g,sel,...)
		if not is_set(sel) then return orig(g,sel,...) end
		local order,parts=by_team(g,sel)
		if not order then return orig(g,sel,...) end
		local res=Group.CreateGroup()
		for _,team in ipairs(order) do
			local part=orig(parts[team],team,...)
			if part then res:Merge(part) end
		end
		return res
	end
end
-- "Discard 1 random card from your opponent's hand": one from each affected team
local random_select=Group.RandomSelect
Group.RandomSelect=function(g,p,ct,...)
	if #g==0 or g:IsExists(function(c) return not c:IsLocation(LOCATION_HAND) end,1,nil) then return random_select(g,p,ct,...) end
	local user=p
	if is_set(p) then user=1-p end
	local order,parts=by_team(g,1-user)
	if not order then return random_select(g,p,ct,...) end
	local res=Group.CreateGroup()
	for _,team in ipairs(order) do
		if #parts[team]>0 then res:Merge(random_select(parts[team],p,math.min(ct,#parts[team]),...)) end
	end
	return res
end

-- Giving a card to "your opponent": the user chooses which one, unless it is already theirs
local TEAM_NAME=)lua" TEAMS_NUMBER(TEAM_OPTION(0)) R"lua(
local function choose_team(user,teams)
	if #teams<2 or not Duel.CanAskPlayer() then return teams[1] end
	local names={}
	for i,team in ipairs(teams) do names[i]=TEAM_NAME+team end
	return teams[Duel.SelectOption(user,table.unpack(names))+1]
end
local function receiver(user,card,p,free)
	local open={}
	for _,team in ipairs(teams_in(p)) do
		if card:GetControler()==team and not card:IsOnField() then return team end
		if free(team) then open[#open+1]=team end
	end
	if #open==0 then return teams_in(p)[1] end
	return choose_team(user,open)
end
local function acting(p,sumplayer)
	if is_set(sumplayer) or not sumplayer then return 1-p end
	return sumplayer
end
local function monster_zone(team) return Duel.GetLocationCount(team,LOCATION_MZONE)>0 end
local special_summon=Duel.SpecialSummon
Duel.SpecialSummon=function(target,sumtype,sumplayer,toplayer,...)
	if not is_set(toplayer) then return special_summon(target,sumtype,sumplayer,toplayer,...) end
	local own=rawequal(sumplayer,toplayer)
	if own and target.GetFirst then
		local order,parts=by_team(target,toplayer)
		if order then
			local count=0
			for _,team in ipairs(order) do count=count+special_summon(parts[team],sumtype,team,team,...) end
			return count
		end
	end
	local card=target
	if target.GetFirst then card=target:GetFirst() end
	if not card then return 0 end
	local team=receiver(acting(toplayer,sumplayer),card,toplayer,monster_zone)
	return special_summon(target,sumtype,own and team or sumplayer,team,...)
end
local summon_step=Duel.SpecialSummonStep
Duel.SpecialSummonStep=function(card,sumtype,sumplayer,toplayer,...)
	if not is_set(toplayer) then return summon_step(card,sumtype,sumplayer,toplayer,...) end
	local team=receiver(acting(toplayer,sumplayer),card,toplayer,monster_zone)
	return summon_step(card,sumtype,rawequal(sumplayer,toplayer) and team or sumplayer,team,...)
end
local get_control=Duel.GetControl
Duel.GetControl=function(target,p,...)
	if not is_set(p) then return get_control(target,p,...) end
	return get_control(target,choose_team(1-p,(function()
		local open={}
		for _,team in ipairs(teams_in(p)) do if monster_zone(team) then open[#open+1]=team end end
		return #open>0 and open or teams_in(p)
	end)()),...)
end
local move_to_field=Duel.MoveToField
Duel.MoveToField=function(card,mover,p,loc,...)
	if not is_set(p) then return move_to_field(card,mover,p,loc,...) end
	local team=receiver(acting(p,mover),card,p,function(t) return loc==LOCATION_FZONE or loc==LOCATION_PZONE or Duel.GetLocationCount(t,loc)>0 end)
	return move_to_field(card,rawequal(mover,p) and team or mover,team,loc,...)
end
-- "Your opponent controls more cards than you" is asked about each opposing team: the largest (or the
-- smallest) opposing team is the one to compare with. How: "max" or "min"; name: a counting function
function Duel.OpposingCount(how,name,...)
	local args,best=table.pack(...),nil
	local at=name=="GetMatchingGroupCount" and 2 or 1
	local p=args[at]
	if args[at+1]==0 then args[at+1],args[at+2]=args[at+2],0 else p=1-p end
	for _,team in ipairs{Duel.GetOpposingTeams(p)} do
		args[at]=team
		local n=Duel[name](table.unpack(args,1,args.n))
		if not best or (how=="max" and n>best) or (how=="min" and n<best) then best=n end
	end
	return best or 0
end
local function counts_opponent(name,args)
	if name=="GetLP" then return args:find("^%(1%-") end
	if name=="GetMatchingGroupCount" then return args:find(",1%-%w+,LOCATION") or args:find(",%w+,0,LOCATION") end
	return args:find("^%(1%-%w+,LOCATION") or args:find("^%(%w+,0,LOCATION")
end
local function adapt_comparison(name1,args1,op,name2,args2)
	local countable={GetLP=true,GetFieldGroupCount=true,GetMatchingGroupCount=true}
	if not countable[name1] or not countable[name2] then return end
	local first,second=counts_opponent(name1,args1),counts_opponent(name2,args2)
	if not first==not second then return end
	local more=op:find("[>%-]")~=nil
	local how=(more==not not first) and "max" or "min"
	local function opposing(name,args) return 'Duel.OpposingCount("'..how..'","'..name..'",'..args:sub(2) end
	return (first and opposing(name1,args1) or "Duel."..name1..args1)..op..(second and opposing(name2,args2) or "Duel."..name2..args2)
end
-- Card scripts that name both players as 0 and 1 are adapted while they load (interpreter::load_script)
-- Cards whose numbers depend on the team, so they cannot be worked out for all of them together.
-- Evenly Matched: every opposing team with more cards than you banishes its own surplus.
-- Nibiru: tributes everything; every opposing team that lost monsters gets a token with their ATK and DEF.
local OWN_SCRIPTS={
	["c27204311.lua"]=[[
function s.operation(e,tp,eg,ep,ev,re,r,rp)
	local c=e:GetHandler()
	local g=Duel.GetMatchingGroup(aux.FaceupFilter(Card.IsReleasableByEffect),tp,LOCATION_MZONE,LOCATION_MZONE,nil)
	if Duel.Release(g,REASON_EFFECT)==0 then return end
	if not c:IsRelateToEffect(e) then return end
	local og=Duel.GetOperatedGroup()
	if Duel.GetLocationCount(tp,LOCATION_MZONE)<=0 or Duel.SpecialSummon(c,0,tp,tp,false,false,POS_FACEUP)==0 then return end
	local separate=false
	for _,team in ipairs(Duel.GetTeams(tp)) do
		local lost=og:Filter(function(tc) return tc:GetPreviousControler()==team end,nil)
		if team~=tp and #lost>0 and Duel.GetMZoneCount(team,nil,tp)>0 then
			local atk=lost:GetSum(s.operationvalueatk)
			local def=lost:GetSum(s.operationvaluedef)
			if Duel.IsPlayerCanSpecialSummonMonster(tp,id+1,0,TYPES_TOKEN,atk,def,11,RACE_ROCK,ATTRIBUTE_LIGHT,POS_FACEUP,team) then
				if not separate then Duel.BreakEffect() separate=true end
				local token=Duel.CreateToken(tp,id+1)
				if Duel.SpecialSummonStep(token,0,tp,team,false,false,POS_FACEUP) then
					for code,value in pairs{[EFFECT_SET_ATTACK]=atk,[EFFECT_SET_DEFENSE]=def} do
						local e1=Effect.CreateEffect(c)
						e1:SetType(EFFECT_TYPE_SINGLE)
						e1:SetCode(code)
						e1:SetValue(value)
						e1:SetReset(RESET_EVENT|RESETS_STANDARD)
						token:RegisterEffect(e1)
					end
				end
			end
		end
	end
	if separate then Duel.SpecialSummonComplete() end
end
]],
	["c15693423.lua"]=[[
local function surplus(tp,team,extra)
	if Duel.IsPlayerAffectedByEffect(team,30459350) then return 0 end
	return Duel.GetFieldGroupCount(team,LOCATION_ONFIELD,0)-Duel.GetFieldGroupCount(tp,LOCATION_ONFIELD,0)-extra
end
function s.target(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk~=0 then return end
	local extra=e:GetHandler():IsLocation(LOCATION_HAND) and 1 or 0
	for _,team in ipairs{Duel.GetOpposingTeams(tp)} do
		if surplus(tp,team,extra)>0 and Duel.GetFieldGroup(team,LOCATION_ONFIELD,0):IsExists(Card.IsAbleToRemove,1,nil,team,POS_FACEDOWN,REASON_RULE) then return true end
	end
	return false
end
function s.activate(e,tp,eg,ep,ev,re,r,rp)
	for _,team in ipairs{Duel.GetOpposingTeams(tp)} do
		local ct=surplus(tp,team,0)
		if ct>0 then
			Duel.Hint(HINT_SELECTMSG,team,HINTMSG_REMOVE)
			local sg=Duel.GetFieldGroup(team,LOCATION_ONFIELD,0):FilterSelect(team,Card.IsAbleToRemove,ct,ct,nil,team,POS_FACEDOWN,REASON_RULE)
			Duel.Remove(sg,POS_FACEDOWN,REASON_RULE,PLAYER_NONE,team)
		end
	end
end
function s.handcon(e)
	local tp=e:GetHandlerPlayer()
	if Duel.GetFieldGroupCount(tp,LOCATION_ONFIELD,0)>0 then return false end
	for _,team in ipairs{Duel.GetOpposingTeams(tp)} do
		if Duel.GetFieldGroupCount(team,LOCATION_ONFIELD,0)>1 then return true end
	end
	return false
end
local initial_effect=s.initial_effect
function s.initial_effect(c)
	-- Asked for each opposing team, so that only those that qualify now are affected
	local new_target=s.target
	initial_effect(c)
	local e=c:GetActivateEffect()
	local phase=e:GetCondition()
	e:SetCondition(function(e,tp,...) return phase(e,tp,...) and new_target(e,tp,nil,0,0,nil,0,0,0) end)
end
]],
}
function Duel.AdaptScript(text,name)
	local count=#Duel.GetTeams()
	-- "i" is usually a plain counter; here it is a player
	text=text:gsub("for i=0,1 do(%s+if [%w_]+:IsExists%(Card%.IsControler,1,nil,i%))","for _,i in ipairs(Duel.GetTeams()) do%1")
	for _,op in ipairs{">=","<=",">","<","-"} do
		text=text:gsub("Duel%.(%a+)(%b())%s*("..op:gsub("%-","%%-")..")%s*Duel%.(%a+)(%b())",adapt_comparison)
	end
	local lines,previous={},nil
	for line in (text.."\n"):gmatch("(.-)\r?\n") do
		-- for p=0,1 do
		local before,var,after=line:match("^(.-)for (%a+)=0,1 do(.*)$")
		if var and var~="i" then line=before.."for _,"..var.." in ipairs(Duel.GetTeams()) do"..after end
		-- for p=tp,1-tp,step do
		local first,second
		before,var,first,second,after=line:match("^(.-)for (%a+)=([%a_]+),1%-([%a_]+),.- do(.*)$")
		if var and first==second then line=before.."for _,"..var.." in ipairs(Duel.GetTeams("..first..")) do"..after end
		-- s[0]=X and s[1]=X: the same start value for every team
		local name,value=line:match("^%s*([%w_%.]+)%[1%]=(.-)%s*$")
		if name and previous then
			local name0,value0=previous:match("^%s*([%w_%.]+)%[0%]=(.-)%s*$")
			if name0==name and (value0:gsub("%(0%)","(1)"))==value then
				for team=8,7+count do
					line=line.." "..name.."["..team.."]="..(value:gsub("%(1%)","("..team..")"))
				end
			end
		end
		previous=line
		lines[#lines+1]=line
	end
	text=table.concat(lines,"\n")
	-- utility.lua: reading the bit of "1 - tp" gives whether any opposing team's bit is set
	if text:find("function bit%.extract") then text=text.."\nDuel.AdaptBits()" end
	local own=OWN_SCRIPTS[(name or ""):match("[^/\\]*$")]
	if own then text=text.."\n"..own end
	return text
end
function Duel.AdaptBits()
	local extract=bit.extract
	bit.extract=function(r,field,...)
		if not is_set(field) then return extract(r,field,...) end
		local res=0
		for _,team in ipairs(teams_in(field)) do res=res|extract(r,team,...) end
		return res
	end
end
)lua"
