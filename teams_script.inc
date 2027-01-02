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
-- Scripts that mean both players write 0 and 1: here the first team, and every other one
local ALL_TEAMS=#Duel.GetTeams()
local function each(lib,idx,how,names)
	local join=combine[how]
	for _,name in ipairs(names) do
		local orig=lib[name]
		lib[name]=function(...)
			local p=select(idx,...)
			if p==1 then
				local args,res=table.pack(...),nil
				for team=9,7+ALL_TEAMS do
					args[idx]=team
					local r=orig(table.unpack(args,1,args.n))
					if team==9 then res=r elseif how=="max" then res=combine.sum(res,r) else res=join(res,r) end
				end
				return res
			end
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
for _,name in ipairs{"SelectMatchingCard","SelectTarget"} do
	local orig=Duel[name]
	Duel[name]=function(...)
		local sel,_,self,loc1,loc2=...
		if not is_set(sel) then return orig(...) end
		local args=table.pack(...)
		if loc1==0 and loc2~=0 and not is_set(self) and self==1-sel then
			-- The same cards, written from the user's side
			args[3],args[4],args[5]=sel,loc2,0
		elseif not rawequal(sel,self) or loc2~=0 then return orig(...) end
		local res
		for _,team in ipairs(teams_in(sel)) do
			res=combine.group(res,orig(swapped(args,sel,team)))
		end
		return res or Group.CreateGroup()
	end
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
-- The only opposing team with cards in the group, or else the set itself
local function concerned(g,p)
	local found
	local tc=g:GetFirst()
	while tc do
		local team=tc:GetControler()
		if team==p then
			if found and found~=team then return p end
			found=team
		end
		tc=g:GetNext()
	end
	return found or p
end
for _,name in ipairs{"SelectWithSumEqual","SelectWithSumGreater"} do
	local orig=Group[name]
	Group[name]=function(g,sel,...)
		if is_set(sel) then sel=concerned(g,sel) end
		return orig(g,sel,...)
	end
end
local select_unselect=Group.SelectUnselect
Group.SelectUnselect=function(g,picked,sel,...)
	if is_set(sel) then
		local all=g
		if picked then all=combine.group(g,picked) end
		sel=concerned(all,sel)
	end
	return select_unselect(g,picked,sel,...)
end
-- A question to "your opponent" about targeted cards is for the team that controls them
for _,name in ipairs{"SelectYesNo","SelectOption","SelectEffect"} do
	local orig=Duel[name]
	if orig then
		Duel[name]=function(p,...)
			if is_set(p) and Duel.GetCurrentChain()>0 then
				local g=Duel.GetChainInfo(0,8) -- the targeted cards
				if g then p=concerned(g,p) end
			end
			return orig(p,...)
		end
	end
end
for _,name in ipairs{"Select","FilterSelect"} do
	local orig=Group[name]
	Group[name]=function(g,sel,...)
		if not is_set(sel) then return orig(g,sel,...) end
		local order,parts=by_team(g,sel)
		if not order then return orig(g,concerned(g,sel),...) end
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
-- "To your opponent's hand/Deck": their own cards go back to whoever owns them; the user chooses who gets
-- any other card
for _,name in ipairs{"SendtoHand","SendtoDeck","SendtoExtraP"} do
	local orig=Duel[name]
	Duel[name]=function(target,p,...)
		if not is_set(p) then return orig(target,p,...) end
		local user=1-p
		local function theirs(card) return card:GetOwner()==p end
		local function anyone() return true end
		if not target.GetFirst then
			if theirs(target) then return orig(target,nil,...) end
			return orig(target,receiver(user,target,p,anyone),...)
		end
		local back=target:Filter(theirs,nil)
		if #back==#target then return orig(target,nil,...) end
		local given=target:Filter(function(card) return not theirs(card) end,nil)
		local team=receiver(user,given:GetFirst(),p,anyone)
		if #back==0 then return orig(target,team,...) end
		return orig(back,nil,...)+orig(given,team,...)
	end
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
-- Effects where every player, or "your opponent", may do something: each opposing team does so on its own.
-- The teams "1 - p" stands for, in turn order. If the chain targets cards of only one of them and
-- `about_targets` is set, the question is for that team.
function Duel.EachOpposing(p,about_targets)
	if is_set(p) then return {1-p} end
	if about_targets and Duel.GetCurrentChain()>0 then
		local g=Duel.GetChainInfo(0,8)
		local team=g and concerned(g,1-p)
		if team and not is_set(team) then return {team} end
	end
	return {Duel.GetOpposingTeams(p)}
end
-- What one opposing team can choose from: its own cards, unless none of them are the opponents'
function Duel.PartOf(g,team,user)
	if not g or not g.GetFirst or is_set(user) or not g:IsExists(function(c) return c:GetControler()~=user end,1,nil) then return g end
	return g:Filter(function(c) return c:GetControler()==team end,nil)
end
function Duel.LPGap(p)
	local gap=0
	for _,team in ipairs(Duel.GetTeams()) do gap=math.max(gap,math.abs(Duel.GetLP(p)-Duel.GetLP(team))) end
	return gap
end
-- A script's own function with a player as argument number `idx`, repeated for every team in a set
function Duel.PerTeam(f,idx)
	return function(...)
		local p=select(idx,...)
		if not is_set(p) then return f(...) end
		local args=table.pack(...)
		for _,team in ipairs(teams_in(p)) do f(swapped(args,p,team)) end
	end
end
-- Effects between two players (e.g. Creature Swap): the user picks which opponent takes part
function Duel.ChooseOpponent(user,able)
	local open={}
	for _,team in ipairs(Duel.EachOpposing(user)) do
		if able(team) then open[#open+1]=team end
	end
	if #open==0 then return Duel.EachOpposing(user)[1] end
	return choose_team(user,open)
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
)lua" R"lua(
-- Many cards note what happened this turn for player 0 and for player 1 separately. who(card) gives the
-- team a card counts for, or nil.
function Duel.TeamsOf(g,who)
	local teams,seen={},{}
	for tc in g:Iter() do
		local team=who(tc)
		if team then seen[team]=true end
	end
	for _,team in ipairs(Duel.GetTeams()) do
		if seen[team] then teams[#teams+1]=team end
	end
	return teams
end
function Duel.TeamBits(g,who)
	local bits=0
	for _,team in ipairs(Duel.TeamsOf(g,who)) do bits=bits|(1<<team) end
	return bits
end
function Duel.FlagTeams(code,g,who)
	for _,team in ipairs(Duel.TeamsOf(g,who)) do
		Duel.RegisterFlagEffect(team,code,RESET_PHASE|PHASE_END,0,1)
	end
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
)lua" R"lua(
	-- These cards note things for player 0 and player 1, or ask about them, by number
	["c94145021.lua"]=[[
function s.regcon(e,tp,eg)
	if Duel.IsPhase(PHASE_DRAW) or Duel.IsPhase(PHASE_DAMAGE) then return false end
	local bits=Duel.TeamBits(eg,function(tc) return tc:IsPreviousLocation(LOCATION_DECK) and tc:GetControler() end)
	e:SetLabel(bits)
	return bits~=0
end
function s.condition(e,tp,eg,ep,ev)
	return bit.extract(ev,1-tp)~=0
end
]],
	["c33327029.lua"]=[[
function s.regcon(e,tp,eg)
	local bits=Duel.TeamBits(eg,function(tc)
		return tc:IsReason(REASON_BATTLE|REASON_EFFECT) and tc:IsPreviousLocation(LOCATION_ONFIELD) and tc:GetPreviousControler()
	end)
	e:SetLabel(bits)
	return bits~=0
end
function s.condition(e,tp,eg,ep,ev)
	return bit.extract(ev,tp)~=0
end
]],
	["c93671934.lua"]=[[
function s.damcon(e,tp,eg)
	local bits=Duel.TeamBits(eg,function(tc) return s.filter(tc) and tc:GetControler() end)
	e:SetLabel(bits)
	return bits~=0
end
function s.damtg(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk==0 then return true end
	local p=PLAYER_ALL
	for _,team in ipairs(Duel.GetTeams()) do
		if e:GetLabel()==1<<team then p=team end
	end
	Duel.SetOperationInfo(0,CATEGORY_DAMAGE,nil,0,p,1000)
end
function s.damop(e,tp)
	for _,team in ipairs(Duel.GetTeams(tp)) do
		if bit.extract(e:GetLabel(),team)~=0 then Duel.Damage(team,1000,REASON_EFFECT,true) end
	end
	Duel.RDComplete()
end
]],
	["c18654201.lua"]=[[
function s.regop(e,tp,eg,ep,ev,re,r,rp)
	local bits=Duel.TeamBits(eg,function(tc) return tc:IsPreviousLocation(LOCATION_MZONE) and tc:IsMonster() and tc:GetControler() end)
	if bits~=0 then Duel.RaiseSingleEvent(e:GetHandler(),EVENT_CUSTOM+id,re,r,rp,ep,bits) end
end
function s.hdtg(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk==0 then return e:GetHandler():IsRelateToEffect(e) end
	local p=PLAYER_ALL
	for _,team in ipairs(Duel.GetTeams()) do
		if ev==1<<team then p=team end
	end
	Duel.SetOperationInfo(0,CATEGORY_TOGRAVE,nil,1,p,LOCATION_HAND)
end
function s.hdop(e,tp,eg,ep,ev)
	if not e:GetHandler():IsRelateToEffect(e) or e:GetHandler():IsFacedown() then return end
	for _,team in ipairs(Duel.GetTeams()) do
		if bit.extract(ev,team)~=0 then Duel.DiscardHand(team,nil,1,1,REASON_EFFECT) end
	end
end
]],
	["c48171151.lua"]=[[
function s.desgroupregop(e,tp,eg,ep,ev,re,r,rp)
	local tg=eg:Filter(s.spconfilter,nil)
	if #tg==0 then return end
	for tc in tg:Iter() do tc:RegisterFlagEffect(id,RESET_CHAIN,0,1) end
	if Duel.GetCurrentChain()==0 then s.desgroup:Clear() end
	s.desgroup:Merge(tg)
	s.desgroup:Remove(function(c) return not c:HasFlagEffect(id) end,nil)
	for _,team in ipairs(Duel.TeamsOf(tg,Card.GetPreviousControler)) do
		Duel.RaiseEvent(s.desgroup:Filter(Card.IsPreviousControler,nil,team),EVENT_CUSTOM+id,re,r,rp,team,ev)
	end
end
]],
	["c71645242.lua"]=[[
function s.regcon(e,tp,eg)
	local bits=Duel.TeamBits(eg,function(tc) return s.cfilter(tc,tc:GetControler()) and tc:GetControler() end)
	e:SetLabel(bits)
	return bits~=0
end
function s.atkspop(e,tp,eg,ep,ev)
	local g=eg:Filter(s.atkfilter,nil,e)
	local change=false
	for tc in g:Iter() do
		local half=math.ceil(tc:GetAttack()/2)
		local e1=Effect.CreateEffect(e:GetHandler())
		e1:SetType(EFFECT_TYPE_SINGLE)
		e1:SetCode(EFFECT_SET_ATTACK_FINAL)
		e1:SetValue(half)
		e1:SetReset(RESET_EVENT|RESETS_STANDARD)
		tc:RegisterEffect(e1)
		if not tc:IsImmuneToEffect(e1) and half==tc:GetAttack() then change=true end
	end
	if not change then return end
	for _,team in ipairs(Duel.GetTeams(tp)) do
		if bit.extract(ev,team)~=0 and Duel.GetLocationCount(1-team,LOCATION_MZONE)>0
			and Duel.IsPlayerCanSpecialSummonMonster(team,TOKEN_ROSE,SET_ROSE,TYPES_TOKEN,800,800,2,RACE_PLANT,ATTRIBUTE_DARK,POS_FACEUP_ATTACK,1-team) then
			local token=Duel.CreateToken(team,TOKEN_ROSE)
			Duel.SpecialSummonStep(token,0x20,team,1-team,false,false,POS_FACEUP_ATTACK)
		end
	end
	Duel.SpecialSummonComplete()
end
]],
	["c75782277.lua"]=[[
function s.check(e,tp,eg,ep,ev,re,r,rp)
	local g=eg:Filter(function(tc) return tc:IsFaceup() and tc:IsCode(CARD_HARPIE_LADY,CARD_HARPIE_LADY_SISTERS) end,nil)
	for _,team in ipairs(Duel.TeamsOf(g,Card.GetControler)) do
		Duel.RaiseEvent(g:Filter(Card.IsControler,nil,team),EVENT_CUSTOM+id,re,r,rp,team,0)
	end
end
]],
	["c94585852.lua"]=[[
function s.regop(e,tp,eg,ep,ev,re,r,rp)
	local g=eg:Filter(s.regfilter,nil)
	for _,team in ipairs(Duel.TeamsOf(g,Card.GetControler)) do
		local level=0
		for tc in g:Iter() do
			if tc:GetControler()==team then level=math.max(level,tc:GetLevel()) end
		end
		if level>0 then Duel.RaiseEvent(Group.CreateGroup(),EVENT_CUSTOM+id,re,r,rp,team,level) end
	end
end
]],
	["c32835363.lua"]=[[
function s.regcon(e,tp,eg)
	local bits=Duel.TeamBits(eg,function(tc)
		return tc:IsPreviousLocation(LOCATION_MZONE) and tc:IsMonster() and tc:IsReason(REASON_EFFECT) and tc:GetControler()
	end)
	e:SetLabel(bits)
	return bits~=0
end
function s.regop(e,tp)
	Duel.RaiseSingleEvent(e:GetHandler(),EVENT_CUSTOM+id,e,0,tp,tp,e:GetLabel())
end
function s.damtg(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk==0 then return e:GetHandler():IsRelateToEffect(e) end
	local p=PLAYER_ALL
	for _,team in ipairs(Duel.GetTeams()) do
		if ev==1<<team then p=team end
	end
	Duel.SetTargetParam(800)
	Duel.SetOperationInfo(0,CATEGORY_DAMAGE,0,0,p,800)
end
function s.damop(e,tp,eg,ep,ev)
	if not e:GetHandler():IsRelateToEffect(e) then return end
	local d=Duel.GetChainInfo(0,CHAININFO_TARGET_PARAM)
	for _,team in ipairs(Duel.GetTeams(tp)) do
		if bit.extract(ev,team)~=0 then Duel.Damage(team,d,REASON_EFFECT,true) end
	end
	Duel.RDComplete()
end
]],
	["c29307554.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return tc:IsPreviousLocation(LOCATION_MZONE) and tc:IsPreviousPosition(POS_DEFENSE)
			and tc:GetReasonPlayer()~=tc:GetPreviousControler() and tc:GetReasonPlayer()
	end)
end
]],
	["c3972721.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return tc:IsType(TYPE_SYNCHRO) and tc:IsPreviousLocation(LOCATION_MZONE)
			and ((tc:IsReason(REASON_BATTLE) and (tc:GetBattlePosition()&POS_FACEUP)~=0)
			or (not tc:IsReason(REASON_BATTLE) and tc:IsPreviousPosition(POS_FACEUP)))
			and tc:GetPreviousControler()~=tc:GetReasonPlayer() and tc:GetReasonPlayer()
	end)
end
]],
	["c42589641.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return not tc:IsSetCard(SET_TELLARKNIGHT) and tc:GetSummonPlayer()
	end)
end
]],
	["c43383478.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return tc:IsSetCard(SET_RAIDRAPTOR) and tc:IsType(TYPE_XYZ) and tc:IsReason(REASON_DESTROY) and tc:GetPreviousControler()
	end)
end
]],
	["c60621361.lua"]=[[
function s.spcheckop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return tc:GetSummonPlayer()
	end)
end
]],
	["c62161698.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id,eg,function(tc)
		return tc:IsPreviousLocation(LOCATION_MZONE) and tc:GetPreviousControler()
	end)
end
]],
	["c76636978.lua"]=[[
function s.checkop(e,tp,eg)
	Duel.FlagTeams(id+1,eg,function(tc)
		return s.checkfilter(tc) and tc:GetPreviousControler()
	end)
end
]],
	["c17269895.lua"]=[[
function s.checkop(e,tp,eg)
	for tc in eg:Iter() do Duel.RegisterFlagEffect(tc:GetSummonPlayer(),id,RESET_PHASE|PHASE_END,0,1) end
end
]],
	["c27308231.lua"]=[[
function s.checkop()
	for _,team in ipairs(Duel.GetTeams()) do
		local bc=Duel.GetBattleMonster(team)
		if bc and bc:IsSetCard(SET_K9) then Duel.RegisterFlagEffect(team,id,RESET_PHASE|PHASE_END,0,1) end
	end
end
]],
	["c53792930.lua"]=[[
function s.checkop()
	for _,team in ipairs(Duel.GetTeams()) do
		local bc=Duel.GetBattleMonster(team)
		if bc and bc:IsSetCard(SET_K9) then Duel.RegisterFlagEffect(team,id,RESET_PHASE|PHASE_END,0,1) end
	end
end
]],
	["c89405199.lua"]=[[
function s.drop(e,tp,eg,ep,ev)
	local c=e:GetHandler()
	local ct=c:GetFlagEffectLabel(id+ep)
	if ct then c:SetFlagEffectLabel(id+ep,ct+ev)
	else c:RegisterFlagEffect(id+ep,RESETS_STANDARD_PHASE_END,0,1,ev) end
end
function s.damcon(e)
	for _,team in ipairs(Duel.GetTeams()) do
		if e:GetHandler():GetFlagEffect(id+team)>0 then return true end
	end
	return false
end
function s.damtg(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk==0 then return true end
	local hit={}
	for _,team in ipairs(Duel.GetTeams()) do
		if e:GetHandler():GetFlagEffectLabel(id+team) then hit[#hit+1]=team end
	end
	if #hit==1 then Duel.SetOperationInfo(0,CATEGORY_DAMAGE,nil,0,hit[1],e:GetHandler():GetFlagEffectLabel(id+hit[1])*500)
	else Duel.SetOperationInfo(0,CATEGORY_DAMAGE,nil,0,PLAYER_ALL,0) end
end
function s.damop(e,tp)
	local c=e:GetHandler()
	if not c:IsRelateToEffect(e) then return end
	for _,team in ipairs(Duel.GetTeams(tp)) do
		local ct=c:GetFlagEffectLabel(id+team)
		if ct then Duel.Damage(team,ct*500,REASON_EFFECT,true) end
	end
	Duel.RDComplete()
end
]],
)lua" R"lua(
	["c57666212.lua"]=[[
function s.operation(e)
	local tg=Duel.GetChainInfo(0,CHAININFO_TARGET_CARDS):Filter(Card.IsRelateToEffect,nil,e)
	Duel.Destroy(tg,REASON_EFFECT)
	local g=Duel.GetOperatedGroup()
	local lost={}
	for tc in g:Iter() do
		local team=tc:GetPreviousControler()
		lost[team]=(lost[team] or 0)+1
	end
	for _,team in ipairs(Duel.GetTeams()) do
		if lost[team] and Duel.SelectYesNo(team,aux.Stringid(id,1)) then Duel.Draw(team,lost[team],REASON_EFFECT) end
	end
end
]],
	["c47355498.lua"]=[[
local function stops(team) return not Duel.IsPlayerAffectedByEffect(team,EFFECT_NECRO_VALLEY_IM) end
local function moves(ev,category,re)
	local ex,tg,ct,p,v=Duel.GetOperationInfo(ev,category)
	if not ex then return false end
	if (category==CATEGORY_LEAVE_GRAVE or v==LOCATION_GRAVE) and ct>0 and not tg then
		local some,every=false,true
		for _,team in ipairs(Duel.GetTeams()) do
			if p==PLAYER_ALL or p==PLAYER_EITHER or p==team then
				if stops(team) then some=true else every=false end
			end
		end
		if p==PLAYER_EITHER then return every end
		return some
	end
	return tg and #tg>0 and tg:IsExists(function(c) return stops(c:GetControler()) and c:IsHasEffect(EFFECT_NECRO_VALLEY) and c:IsRelateToEffect(re) end,1,nil)
end
function s.disop(e,tp,eg,ep,ev,re)
	if not Duel.IsChainDisablable(ev) or re:GetHandler():IsHasEffect(EFFECT_NECRO_VALLEY_IM) then return end
	for _,category in ipairs{CATEGORY_SPECIAL_SUMMON,CATEGORY_REMOVE,CATEGORY_TOHAND,CATEGORY_TODECK,CATEGORY_TOEXTRA,CATEGORY_EQUIP,CATEGORY_SET,CATEGORY_LEAVE_GRAVE} do
		if moves(ev,category,re) then Duel.NegateEffect(ev) return end
	end
end
]],
	["c95308449.lua"]=[[
function s.winop(e,tp,eg,ep,ev,re,r,rp)
	local won={}
	for _,te in ipairs{Duel.GetPlayerEffect(tp,id)} do
		if te:GetValue()==20 then
			won[te:GetOwnerPlayer()]=(won[te:GetOwnerPlayer()] or 0)+1
		end
	end
	local best,team=0,nil
	for p,n in pairs(won) do
		if n>best then best,team=n,p elseif n==best then team=PLAYER_NONE end
	end
	if team then Duel.Win(team,WIN_REASON_FINAL_COUNTDOWN) end
end
]],
	["c100460005.lua"]=[[
function s.damtg(e,tp,eg,ep,ev,re,r,rp,chk)
	if chk==0 then return true end
	local damage,total,count,one={},0,0,nil
	for tc in eg:Iter() do
		local p=tc:GetPreviousControler()
		if not damage[p] then damage[p]=0 count=count+1 one=p end
		damage[p]=damage[p]+tc:GetBaseAttack()
		total=total+tc:GetBaseAttack()
	end
	e:GetChainData().damage=damage
	Duel.SetOperationInfo(0,CATEGORY_DAMAGE,nil,0,count==1 and one or PLAYER_ALL,total)
end
function s.damop(e,tp)
	local damage=e:GetChainData().damage
	for _,team in ipairs(Duel.GetTeams(tp)) do
		if (damage[team] or 0)>0 then Duel.Damage(team,damage[team],REASON_EFFECT,true) end
	end
	Duel.RDComplete()
end
]],
	["c28566710.lua"]=[[
function s.checkop()
	local left={}
	for _,team in ipairs(Duel.GetTeams()) do
		if Duel.GetFieldGroupCount(team,LOCATION_MZONE,0)>0 then left[#left+1]=team end
	end
	Duel.Win(#left==1 and left[1] or PLAYER_NONE,WIN_REASON_LAST_TURN)
end
]],
	["c43434803.lua"]=[[
function s.operation(e)
	for tc in Duel.GetTargetCards(e):Iter() do
		local p=tc:GetControler()
		Duel.SpecialSummonStep(tc,0,p,p,false,false,POS_FACEDOWN_DEFENSE)
	end
	Duel.SpecialSummonComplete()
end
]],)lua" R"lua(
	["c41350417.lua"]=[[
function s.activate(e,tp)
	local named=false
	for _,p in ipairs(Duel.GetTeams(Duel.GetTurnPlayer())) do
		if s.spresolution(e,p) and p==tp then named=true end
	end
	if Duel.SpecialSummonComplete()==0 or not named then return end
	if Duel.IsExistingMatchingCard(s.thfilter,tp,LOCATION_DECK,0,1,nil) and Duel.SelectYesNo(tp,aux.Stringid(id,2)) then
		Duel.Hint(HINT_SELECTMSG,tp,HINTMSG_ATOHAND)
		local g=Duel.SelectMatchingCard(tp,s.thfilter,tp,LOCATION_DECK,0,1,1,nil)
		if #g>0 then
			Duel.BreakEffect()
			Duel.SendtoHand(g,nil,REASON_EFFECT)
			Duel.ConfirmCards(1-tp,g)
		end
	end
end
]],
	["c46570372.lua"]="s.spsummon=Duel.PerTeam(s.spsummon,2)",
	["c73443672.lua"]="s.ignoresumconsp=Duel.PerTeam(s.ignoresumconsp,2)",
	["c9627468.lua"]="s.insectsp=Duel.PerTeam(s.insectsp,2)",
	["c9074847.lua"]=[[
function s.operation(e,tp)
	local g=Duel.GetMatchingGroup(Card.IsAbleToHand,tp,LOCATION_MZONE,LOCATION_MZONE,nil)
	if #g==0 then return end
	Duel.SendtoHand(g,nil,REASON_EFFECT)
	Duel.BreakEffect()
	local og=Duel.GetOperatedGroup()
	for _,p in ipairs(Duel.GetTeams(tp)) do
		local ct=og:FilterCount(s.thfilter,nil,p)
		if ct>0 then
			Duel.Hint(HINT_SELECTMSG,p,HINTMSG_SPSUMMON)
			for tc in Duel.SelectMatchingCard(p,s.spfilter,p,LOCATION_HAND,0,ct,ct,nil,e,p):Iter() do
				Duel.SpecialSummonStep(tc,0,p,p,false,false,POS_FACEDOWN_DEFENSE)
			end
		end
	end
	Duel.SpecialSummonComplete()
end
]],
	["c77066768.lua"]=[[
function s.declop(e,tp)
	if Duel.GetFieldGroupCount(tp,LOCATION_DECK,0)==0 or Duel.GetFieldGroupCount(tp,0,LOCATION_DECK)==0 then return end
	local decl_type=({[0]=TYPE_MONSTER,TYPE_SPELL,TYPE_TRAP})[e:GetLabel()]
	local bottom={}
	for _,p in ipairs(Duel.GetTeams(tp)) do
		bottom[p]=Duel.GetDeckbottomGroup(p,1):GetFirst()
		if bottom[p] then Duel.ConfirmCards(1-p,bottom[p]) end
	end
	Duel.DisableShuffleCheck()
	for _,p in ipairs(Duel.GetTeams(tp)) do
		local tc=bottom[p]
		if tc and tc:IsType(decl_type) and tc:IsAbleToHand() then
			Duel.SendtoHand(tc,nil,REASON_EFFECT)
			Duel.ConfirmCards(1-p,tc)
			Duel.ShuffleHand(p)
		elseif tc then
			Duel.MoveSequence(tc,SEQ_DECKTOP)
			Duel.ConfirmDecktop(p,1)
		end
	end
end
]],
	["c26964762.lua"]=[[
function s.deckop(e,tp)
	local chosen={}
	for _,p in ipairs(Duel.GetTeams(tp)) do
		Duel.Hint(HINT_SELECTMSG,p,aux.Stringid(id,3))
		chosen[p]=Duel.SelectMatchingCard(p,s.filter,p,LOCATION_DECK,0,1,1,nil):GetFirst()
	end
	for _,p in ipairs(Duel.GetTeams(tp)) do
		if chosen[p] then
			Duel.ShuffleDeck(p)
			Duel.MoveSequence(chosen[p],0)
			Duel.ConfirmDecktop(p,1)
		end
	end
end
]],
	["c73414375.lua"]=[[
function s.operation(e,tp)
	local g=Group.CreateGroup()
	for _,p in ipairs(Duel.GetTeams(Duel.GetTurnPlayer())) do
		if Duel.IsExistingMatchingCard(s.rmfilter,p,0,LOCATION_MZONE|LOCATION_GRAVE,1,g,p) and Duel.SelectYesNo(p,aux.Stringid(id,1)) then
			Duel.Hint(HINT_SELECTMSG,p,HINTMSG_REMOVE)
			local rg=Duel.SelectMatchingCard(p,s.rmfilter,p,0,LOCATION_MZONE|LOCATION_GRAVE,1,3,g,p)
			Duel.HintSelection(rg,true)
			g:Merge(rg)
		end
	end
	Duel.Remove(g,POS_FACEUP,REASON_EFFECT)
end
]],
	["c43940008.lua"]=[[
function s.rvop(e,tp)
	local players,shown=Duel.GetTeams(Duel.GetTurnPlayer()),{}
	for _,p in ipairs(players) do
		if Duel.IsExistingMatchingCard(s.rvfilter,p,LOCATION_DECK,0,1,nil,tp) and Duel.SelectYesNo(p,aux.Stringid(id,2)) then
			Duel.Hint(HINT_SELECTMSG,p,HINTMSG_CONFIRM)
			shown[p]=Duel.SelectMatchingCard(p,s.rvfilter,p,LOCATION_DECK,0,1,1,nil,tp):GetFirst()
		end
	end
	local atk,best,winners={},-1,0
	for _,p in ipairs(players) do
		if shown[p] then
			Duel.ConfirmCards(1-p,shown[p])
			Duel.Remove(shown[p],POS_FACEDOWN,REASON_EFFECT)
			atk[p]=shown[p]:GetAttack()
			best=math.max(best,atk[p])
		end
	end
	for _,p in ipairs(players) do
		if atk[p]==best then winners=winners+1 end
	end
	if winners~=1 then return end
	for _,p in ipairs(players) do
		if atk[p]==best and Duel.IsExistingMatchingCard(Card.IsCanBeSpecialSummoned,p,LOCATION_HAND,0,1,nil,e,0,p,false,false)
			and Duel.SelectYesNo(p,aux.Stringid(id,3)) then
			Duel.Hint(HINT_SELECTMSG,p,HINTMSG_SPSUMMON)
			local sc=Duel.SelectMatchingCard(p,Card.IsCanBeSpecialSummoned,p,LOCATION_HAND,0,1,1,nil,e,0,p,false,false):GetFirst()
			if sc and Duel.SpecialSummonStep(sc,0,p,p,false,false,POS_FACEUP) then
				local e1=Effect.CreateEffect(e:GetHandler())
				e1:SetDescription(3205)
				e1:SetProperty(EFFECT_FLAG_CLIENT_HINT)
				e1:SetType(EFFECT_TYPE_SINGLE)
				e1:SetCode(EFFECT_DIRECT_ATTACK)
				e1:SetReset(RESET_EVENT|RESETS_STANDARD)
				sc:RegisterEffect(e1)
			end
			Duel.SpecialSummonComplete()
		end
	end
end
]],
	["c57314798.lua"]=[[
function s.desop(e,tp)
	local g=Duel.GetMatchingGroup(nil,tp,LOCATION_MZONE,LOCATION_MZONE,nil)
	if Duel.Destroy(g,REASON_EFFECT)==0 then return end
	Duel.BreakEffect()
	local chosen={}
	for _,p in ipairs(Duel.GetTeams(tp)) do
		Duel.Hint(HINT_SELECTMSG,p,HINTMSG_SET)
		chosen[p]=Duel.SelectMatchingCard(p,s.setfilter,p,LOCATION_GRAVE,0,1,1,nil,p):GetFirst()
		if chosen[p] and chosen[p]:IsHasEffect(EFFECT_NECRO_VALLEY) then return end
	end
	for _,p in ipairs(Duel.GetTeams(tp)) do
		if chosen[p] then Duel.SSet(p,chosen[p]) end
	end
end
]],
	["c100464005.lua"]=[[
function s.activate(e,tp)
	if Duel.GetFieldGroupCount(tp,LOCATION_DECK,0)<2 or Duel.GetFieldGroupCount(tp,0,LOCATION_DECK)<2 then return end
	local players,cards,number,all={},{},{},Group.CreateGroup()
	for _,p in ipairs(Duel.GetTeams(tp)) do
		if Duel.GetFieldGroupCount(p,LOCATION_DECK,0)>1 then players[#players+1]=p end
	end
	for _,p in ipairs(players) do cards[p]=s.select_cards(p) all:Merge(cards[p]) end
	Duel.BreakEffect()
	for _,p in ipairs(players) do number[p]=Duel.AnnounceNumberRange(p,0,4) end
	Duel.BreakEffect()
	for _,p in ipairs(players) do Duel.ConfirmDecktop(p,2) end
	local monsters=all:FilterCount(Card.IsMonster,nil)
	for _,p in ipairs(players) do s.compare_numbers(number[p],monsters,cards[p],p) end
end
]],
	["c25964547.lua"]=[[
function s.operation(e,tp)
	local g=Duel.GetMatchingGroup(s.filter,tp,LOCATION_DECK|LOCATION_HAND,0,nil)
	if g:GetClassCount(Card.GetCode)<2 then return end
	Duel.Hint(HINT_SELECTMSG,tp,aux.Stringid(id,0))
	local mine=g:Select(tp,1,1,nil):GetFirst()
	g:Remove(Card.IsCode,nil,mine:GetCode())
	Duel.Hint(HINT_SELECTMSG,tp,aux.Stringid(id,1))
	local theirs=g:Select(tp,1,1,nil):GetFirst()
	Duel.PlaceFieldSpell(mine,tp,tp)
	Duel.PlaceFieldSpell(theirs,tp,1-tp)
end
]],
	["c48736598.lua"]=[[
local function pointed()
	return setmetatable({},{__index=function(_,p) return aux.GetMMZonesPointedTo(p) end})
end
function s.sptg(e,tp,eg,ep,ev,re,r,rp,chk)
	local zones=pointed()
	if chk==0 then return Duel.IsExistingMatchingCard(s.spfilter,tp,LOCATION_HAND|LOCATION_GRAVE,0,1,nil,e,tp,tp,zones) or Duel.IsExistingMatchingCard(s.spfilter,tp,LOCATION_HAND|LOCATION_GRAVE,0,1,nil,e,tp,1-tp,zones) end
	Duel.SetOperationInfo(0,CATEGORY_SPECIAL_SUMMON,nil,1,tp,LOCATION_HAND|LOCATION_GRAVE)
end
function s.spop(e,tp)
	local zones=pointed()
	local from=LOCATION_HAND|LOCATION_GRAVE
	local g=Duel.GetMatchingGroup(aux.NecroValleyFilter(s.spfilter),tp,from,0,nil,e,tp,tp,zones)+Duel.GetMatchingGroup(aux.NecroValleyFilter(s.spfilter),tp,from,0,nil,e,tp,1-tp,zones)
	if #g==0 then return end
	local ft=0
	for _,team in ipairs(Duel.GetTeams(tp)) do ft=ft+Duel.GetLocationCount(team,LOCATION_MZONE,tp,LOCATION_REASON_TOFIELD,zones[team]) end
	Duel.Hint(HINT_SELECTMSG,tp,HINTMSG_SPSUMMON)
	local sg=g:Select(tp,1,Duel.IsPlayerAffectedByEffect(tp,CARD_BLUEEYES_SPIRIT) and 1 or math.min(ft,2),nil)
	for tc in sg:Iter() do
		local p=tp
		if s.spfilter(tc,e,tp,1-tp,zones) and (not s.spfilter(tc,e,tp,tp,zones) or Duel.SelectYesNo(tp,aux.Stringid(id,2))) then p=1-tp end
		Duel.SpecialSummonStep(tc,0,tp,p,false,false,POS_FACEUP,zones[p])
	end
	Duel.SpecialSummonComplete()
end
]],
}
)lua" R"lua(
-- Small changes to scripts with their own count for "the opponent": what to replace, and with what
local EDITS={
	["c65541655.lua"]={"if Duel.HasFlagEffect(0,id) and Duel.HasFlagEffect(1,id) then return end",""},
	["c69394324.lua"]={"tp==0 and op-1 or 2-op","op==1 and tp or 1-tp"},
	["c95200102.lua"]={"Duel.SelectYesNo(0,","Duel.SelectYesNo(tp,","Duel.SelectYesNo(1,","Duel.SelectYesNo(1-tp,"},
	-- The difference in LP: the largest one between the controller and an opponent
	["c90162951.lua"]={"math.abs(Duel.GetLP(0)-Duel.GetLP(1))","Duel.LPGap(e:GetHandlerPlayer())"},
	["c97637162.lua"]={"math.abs(Duel.GetLP(1)-Duel.GetLP(0))","Duel.LPGap(e:GetHandlerPlayer())"},
	["c22046459.lua"]={"Duel.GetLP(0)~=Duel.GetLP(1)","Duel.LPGap(e:GetHandler():GetControler())>0"},
	["c62991886.lua"]={"Duel.GetLP(0)~=Duel.GetLP(1)","Duel.LPGap(e:GetHandler():GetControler())>0"},
	["c2729965.lua"]={"s.place_on_deck_bottom(1-tp,#g-ct)","for _,p in ipairs(Duel.EachOpposing(tp)) do s.place_on_deck_bottom(p,g:FilterCount(Card.IsControler,nil,p)) end"},
	["c79106360.lua"]={"g2=s.sp(e,1-tp,ct2)","g2=Group.CreateGroup() for _,p in ipairs(Duel.EachOpposing(tp)) do local n=rg:FilterCount(Card.IsControler,nil,p) local part=n>0 and s.sp(e,p,n) if part then g2:Merge(part) end end"},
	["c67248304.lua"]={"math.min(#setg,ct2)","math.min(#setg,g2:FilterCount(Card.IsControler,nil,p))"},
	["c69840739.lua"]={"Duel.Draw(non_turn_player,ct2,REASON_EFFECT)","for _,p in ipairs(Duel.EachOpposing(turn_player)) do local n=og:FilterCount(Card.IsPreviousControler,nil,p) if n>0 then Duel.Draw(p,n,REASON_EFFECT) end end"},
	["c2665273.lua"]={"table.insert(ps,1-tp)","for _,p in ipairs(Duel.EachOpposing(tp)) do table.insert(ps,p) end"},
	["c36809777.lua"]={"if draw[tp] or draw[1-tp] then","if next(draw) then","if draw[1-tp] then","for _,p in ipairs(Duel.EachOpposing(tp)) do if draw[p] then",
		"Duel.Draw(1-tp,s.typecount(1-tp),REASON_EFFECT)","Duel.Draw(p,s.typecount(p),REASON_EFFECT) end"},
	["c25209168.lua"]={"local g2=s.spselect(1-p,e,#tg-ct)","for _,q in ipairs(Duel.EachOpposing(p)) do local g2=s.spselect(q,e,#tg-tg:FilterCount(Card.IsControler,nil,q))",
		"spcount=spcount+Duel.SpecialSummon(g2,0,1-p,1-p,false,false,POS_FACEUP)","spcount=spcount+Duel.SpecialSummon(g2,0,q,q,false,false,POS_FACEUP) end"},
	["c38167722.lua"]={"Select(1-p,","Select(1-tp,","ShuffleHand(1-p)","ShuffleHand(1-tp)"},
	["c75043725.lua"]={"Duel.ConfirmCards(tp,tc2)","Duel.ConfirmCards(tp,g2)"},
	["c89928517.lua"]={"for p=0,1 do","for _,p in ipairs{tp,1-tp} do"},
}
-- Effects between two players: one opponent takes part. Which function, and what that opponent must have
local ONE_OPPONENT={
	["c31036355.lua"]={"activate","Duel.IsExistingMatchingCard(s.filter,p,LOCATION_MZONE,0,1,nil)"},
	["c15305240.lua"]={"activate","Duel.IsExistingMatchingCard(Card.IsAbleToChangeControler,p,LOCATION_MZONE,0,1,nil)"},
	["c89693655.lua"]={"activate","Duel.IsExistingMatchingCard(s.revealfilter,p,LOCATION_DECK,0,1,nil)"},
	["c74191528.lua"]={"thop","Duel.IsExistingMatchingCard(Card.IsAbleToHand,p,LOCATION_DECK,0,5,nil)"},
	["c94431029.lua"]={"activate","Duel.IsExistingMatchingCard(Card.IsFacedown,p,LOCATION_EXTRA,0,1,nil)"},
	["c57319935.lua"]={"activate","Duel.GetFieldGroupCount(p,LOCATION_EXTRA,0)>0"},
	["c34236961.lua"]={"activate","Duel.GetFieldGroupCount(p,LOCATION_HAND,0)>0"},
	["c58761791.lua"]={"replaceop","Duel.IsExistingMatchingCard(Card.IsAbleToHand,p,LOCATION_DECK,0,1,nil)"},
	["c89928517.lua"]={"operation","Duel.IsExistingMatchingCard(s.filter,p,LOCATION_HAND,0,1,nil)"},
}
-- Part of a function that every opposing team goes through: from the first text up to the second
local REPEATED={
	["c12247206.lua"]={"	local ft2=Duel.GetLocationCount(1-tp,LOCATION_MZONE)","	Duel.SpecialSummonComplete()"},
	["c90359458.lua"]={"	Duel.Hint(HINT_SELECTMSG,1-tp,","\nend"},
	["c78053598.lua"]={"	Duel.Hint(HINT_SELECTMSG,1-tp,","\nend"},
	["c92933195.lua"]={"	local ht2=","	Duel.SendtoGrave(g,REASON_EFFECT)"},
}
-- "Your opponent can" where only one of them can: the first to say yes
local ONCE={["c43618262.lua"]=true}
-- Not to be repeated: the other half of the effect is for whoever says no
local AS_WRITTEN={["c16908882.lua"]=true}

local function for_team(text,opp)
	text=text:gsub("1%-tp%f[%W]","_opp")
	if opp then text=text:gsub("%f[%w_]"..opp.."%f[^%w_]","_opp") end
	local lines={}
	for line in (text.."\n"):gmatch("(.-)\n") do
		if not line:find("Select%a+%(tp,") then line=line:gsub("%f[%w_]tp,0,(LOCATION_[%w_|]+)","_opp,%1,0") end
		lines[#lines+1]=line
	end
	return table.concat(lines,"\n")
end
-- Splits "a and b and c"; nil if there is an "or" outside brackets
local function conjuncts(text)
	local parts,depth,from,at={},0,1,1
	while at<=#text do
		local c=text:sub(at,at)
		if c=="(" or c=="{" or c=="[" then depth=depth+1
		elseif c==")" or c=="}" or c=="]" then depth=depth-1
		elseif depth==0 and text:find("^%f[%w_]%a+%f[^%w_]",at) then
			local word=text:match("^%a+",at)
			if word=="or" then return nil end
			if word=="and" then parts[#parts+1]=text:sub(from,at-1) from=at+3 end
			at=at+#word-1
		end
		at=at+1
	end
	parts[#parts+1]=text:sub(from)
	return parts
end
local ACTIONS={"Remove","SendtoHand","SendtoGrave","SendtoDeck","SpecialSummon","Draw","Destroy","Recover","Damage","SSet","ChangePosition","ShuffleDeck","DiscardHand"}
local function acts(text)
	for _,name in ipairs(ACTIONS) do
		if text:find("Duel%."..name.."%(") then return true end
	end
	return false
end
-- if <your opponent can and wants to> then ... end: once for each opposing team. nil: leave it alone
local function repeat_block(block,otherwise,indent,opp,once)
	local from,to
	local head=block:match("^"..indent.."if()%f[^%w_]")
	from=block:find("%f[%w_]then%f[^%w_]",head)
	if not from then return nil end
	local cond,body=block:sub(head,from-1),block:sub(from+4)
	local function theirs(text) return text:find("1%-tp%f[%W]") or (opp and text:find("%f[%w_]"..opp.."%f[^%w_]")) end
	local function asks(text) return text:find("Duel%.SelectYesNo%(1%-tp,") or (opp and text:find("Duel%.SelectYesNo%("..opp..",")) end
	local function picks(text) return text:find("Select%a*%(1%-tp,") or (opp and text:find("Select%a*%("..opp..",")) end
	if cond:find("not Duel%.SelectYesNo") then return nil end
	if not asks(cond) and not (not otherwise and cond:find("GetLocationCount%(") and theirs(cond) and picks(body)) then return nil end
	-- What the effect does before the question happens once
	local first,parts="",conjuncts(cond)
	if parts then
		local last=0
		for i,part in ipairs(parts) do
			if acts(part) and not theirs(part) then last=i end
		end
		if last>0 then
			if otherwise then return nil end
			first="if "..table.concat(parts,"and",1,last).." then "
			cond=table.concat(parts,"and",last+1)
		end
	elseif acts(cond) then return nil end
	cond,body=for_team(cond,opp),for_team(body,opp)
	local groups,seen="",{}
	for _,pattern in ipairs{"([%a_][%w_]*):%a*Select%(_opp,","SelectUnselectGroup%(([%a_][%w_]*),%w+,_opp,"} do
		for name in body:gmatch(pattern) do
			if not seen[name] and not body:find("local "..name.."%f[^%w_]") then
				seen[name]=true
				groups=groups.."local "..name.."=Duel.PartOf("..name..",_opp,tp) "
			end
		end
	end
	local single=once or otherwise
	local res=indent..first..(single and "local _done=false " or "").."for _,_opp in ipairs(Duel.EachOpposing(tp,true)) do "..groups
		.."if "..(single and "not _done and (" or "")..cond..(single and ")" or "").." then "..(single and "_done=true " or "")..body.." end end"
	if otherwise then res=res.." if not _done then "..otherwise.." end" end
	if first~="" then res=res.." end" end
	return res
end
local function repeat_blocks(text,once)
	local lines,res,i={},{},1
	for line in (text.."\n"):gmatch("(.-)\n") do lines[#lines+1]=line end
	local opp
	while i<=#lines do
		local line=lines[i]
		if line:find("^end") then opp=nil end
		opp=line:match("local ([%a_][%w_]*)=1%-tp%s*$") or opp
		local indent=line:match("^(\t+)if%f[^%w_]")
		local done=false
		if indent then
			local j=i
			while j<#lines and not lines[j]:find("%f[%w_]then%f[^%w_]") do j=j+1 end
			if not lines[j]:find("%f[%w_]end%s*$") then
				local middle,last
				local k=j+1
				while k<=#lines and not last do
					if lines[k]:find("^"..indent.."else") then middle=middle and -1 or k end
					if lines[k]:find("^"..indent.."end%f[^%w_]") or (middle==k and lines[k]:find("%f[%w_]end%s*$")) then last=k
					elseif lines[k]:find("^end") then break end
					k=k+1
				end
				if last and middle~=-1 and not (middle and lines[middle]:find("^%s*elseif")) then
					local block,otherwise
					if middle then
						block=table.concat(lines,"\n",i,middle-1)
						otherwise=table.concat(lines,"\n",middle,last):gsub("^%s*else","",1):gsub("end%s*$","",1)
					else block=table.concat(lines,"\n",i,last):gsub("end%s*$","",1) end
					local new=repeat_block(block,otherwise,indent,opp,once)
					if new then res[#res+1]=new i=last+1 done=true end
				end
			end
		end
		if not done then res[#res+1]=line i=i+1 end
	end
	return table.concat(res,"\n")
end
local function replace_plain(text,old,new)
	local from,to=text:find(old,1,true)
	if not from then return text end
	return text:sub(1,from-1)..new..text:sub(to+1)
end
local function adapt_opponents(text,file)
	text=text:gsub("\r\n","\n")
	local edits=EDITS[file]
	for i=1,edits and #edits or 0,2 do text=replace_plain(text,edits[i],edits[i+1]) end
	local one=ONE_OPPONENT[file]
	if one then
		local from=text:find("function s."..one[1].."(",1,true)
		local head=from and select(2,text:find("%)\n",from))
		local to=head and text:find("\nend",head,true)
		if to then
			return text:sub(1,head-1).." local _opp=Duel.ChooseOpponent(tp,function(p) return "..one[2].." end)\n"..for_team(text:sub(head+1,to),nil)..text:sub(to+1)
		end
	end
	local part=REPEATED[file]
	if part then
		local from=text:find(part[1],1,true)
		local to=from and text:find(part[2],from,true)
		if to then return text:sub(1,from-1).."for _,_opp in ipairs(Duel.EachOpposing(tp)) do "..for_team(text:sub(from,to-1),nil).." end "..text:sub(to) end
	end
	if AS_WRITTEN[file] then return text end
	return repeat_blocks(text,ONCE[file])
end
function Duel.AdaptScript(text,name)
	local file=(name or ""):match("[^/\\]*$")
	if file:find("^c%d+%.lua$") then text=adapt_opponents(text,file) end
	local count=ALL_TEAMS
	-- A battle can be between two teams that are both not the first one
	text=text:gsub("(local [%w_]+,[%w_]+)=Duel%.GetBattleMonster%(0%)","%1=Duel.GetAttacker(),Duel.GetAttackTarget()")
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
	local own=OWN_SCRIPTS[file]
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
